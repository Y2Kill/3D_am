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
#include <QCompleter>
#include <QKeyEvent>
#include <QListWidget>
#include <QScreen>
#include <QShortcut>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QHeaderView>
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
#include <QTreeWidget>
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
QSize lastManagerSize;

// Keep related actions together while the viewport has room.
class ActionRow final : public QHBoxLayout {
 public:
  ActionRow() { rules::applySpacing(this, 0); }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return place({0, 0, width, 0}, false); }
  int minimumHeightForWidth(int width) const override { return heightForWidth(width); }
  QSize maximumSize() const override { return {QWIDGETSIZE_MAX, QWIDGETSIZE_MAX}; }
  QSize minimumSize() const override {
    QSize size(0, 0);
    for (int i = 0; i < count(); ++i) size = size.expandedTo(itemAt(i)->minimumSize());
    return size;
  }
  void setGeometry(const QRect& rect) override {
    QLayout::setGeometry(rect);
    place(rect, true);
  }
 private:
  int place(QRect rect, bool layout) const {
    int x = 0, y = 0, height = 0;
    for (int i = 0; i < count(); ++i) {
      auto* item = itemAt(i);
      if (item->isEmpty()) continue;
      const auto size = item->sizeHint();
      if (x && x + size.width() > rect.width()) {
        y += height + spacing();
        x = height = 0;
      }
      if (layout) item->setGeometry(QRect(rect.topLeft() + QPoint(x, y), size));
      x += size.width() + spacing();
      height = qMax(height, size.height());
    }
    return y + height;
  }
};

// A scroll area's automatic minimum does not include the wrapped rows of
// nested panels. Publish their actual height after a resize or font change.
class ActionPanel final : public QWidget {
 protected:
  bool event(QEvent* e) override {
    const bool result = QWidget::event(e);
    if (layout() && (e->type() == QEvent::Resize || e->type() == QEvent::LayoutRequest))
      setMinimumHeight(qMax(0, layout()->totalHeightForWidth(width())));
    return result;
  }
};

ActionRow* rowOf(QVBoxLayout* box) {
  auto* row = new ActionRow;
  box->addLayout(row);
  return row;
}
void assetSection(QVBoxLayout* box) {
  rules::addSection(box, TagManager::tr("On assets"),
      TagManager::tr("Rewrites asset files. You check the list first. No undo."));
}

class Form final : public QDialog {
 public:
  QFormLayout* rows = new QFormLayout;
  QLabel* error = info();
  QPushButton* submit;
  std::function<void()> validate;
  Form(QWidget* parent, const QString& id, const QString& title, const QString& verb) : QDialog(parent) {
    setObjectName(id);
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    rules::applySpacing(layout);
    layout->addStrut(qMin(rules::questionWidth, screen()->availableGeometry().width() - 4) - 2 * rules::margin);
    rows->setRowWrapPolicy(QFormLayout::WrapLongRows);
    rows->setSpacing(rules::gap);
    layout->addLayout(rows);
    error->setObjectName("formError");
    error->hide();
    layout->addWidget(error);
    auto* choices = new QDialogButtonBox(QDialogButtonBox::Cancel);
    submit = choices->addButton(verb, QDialogButtonBox::AcceptRole);
    submit->setObjectName("formSubmit");
    layout->addWidget(choices);
    submit->setDefault(true);
    connect(choices, &QDialogButtonBox::accepted, this, [this] { if (validate) validate(); });
    connect(choices, &QDialogButtonBox::rejected, this, &QDialog::reject);
  }
  QLineEdit* input(QString id, QString label, QString value = {}) {
    auto* field = new QLineEdit(value);
    field->setObjectName(id);
    rows->addRow(label, field);
    return field;
  }
  void fail(const QString& reason, QWidget* field = nullptr) {
    if (field) {
      int row, anchor;
      QFormLayout::ItemRole role;
      QWidget* target = field;
      while (rows->indexOf(target) < 0 && target->parentWidget() && target->parentWidget() != this)
        target = target->parentWidget();
      rows->getWidgetPosition(target, &row, &role);
      if (row >= 0) {
        if (rows->indexOf(error) >= 0) {
          const auto old = rows->takeRow(error);
          delete old.fieldItem;
        } else layout()->removeWidget(error);
        rows->getWidgetPosition(target, &anchor, &role);
        rows->insertRow(anchor + 1, error);
      }
      field->setFocus();
    }
    error->setText(reason);
    error->show();
    rules::sizeToContents(*this);
  }
  std::function<void(QString)> saving() {
    setEnabled(false);
    return [form = QPointer<Form>(this)](QString reason) {
      if (!form) return;
      form->setEnabled(true);
      if (reason.isEmpty()) form->accept();
      else form->fail(reason);
    };
  }
  void reject() override { if (isEnabled()) QDialog::reject(); }
  int run() {
    // The button box is constructed before the form fields. Start in the first
    // editable row and keep Cancel as the default for destructive questions.
    auto* cancel = findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel);
    if (cancel->isDefault()) { submit->setAutoDefault(false); cancel->setFocus(); }
    else {
      submit->setDefault(true);
      auto* first = findChild<QLineEdit*>();
      if (first && !first->isReadOnly()) first->setFocus();
      else if (auto* picker = findChild<QTreeWidget*>()) picker->setFocus();
      else submit->setFocus();
    }
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    rules::sizeToContents(*this);
    return exec();
  }
};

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
  resize((lastManagerSize.isValid() ? lastManagerSize : QSize(rules::workWidth, 610)).boundedTo(screen()->availableGeometry().size() - QSize(4, 4)));
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  tabs = new QTabBar;
  tabs->setObjectName("managerTabs");
  tabs->setAccessibleName(tr("Library metadata"));
  tabs->setExpanding(false);
  tabs->addTab(tr("Tags"));
  tabs->addTab(tr("Categories"));
  tabs->addTab(tr("Fields"));
  layout->addWidget(tabs);
  auto* top = new QHBoxLayout;
  top->setSpacing(rules::gap);
  controls = new QHBoxLayout;
  controls->setSpacing(rules::gap);
  search = new QLineEdit;
  search->setClearButtonEnabled(true);
  if (auto* clearButton = search->findChild<QToolButton*>()) clearButton->setAccessibleName(tr("Clear search"));
  search->setObjectName("managerSearch");
  top->addWidget(search, 1);
  top->addLayout(controls);
  auto* add = buttons["newTag"] = new QPushButton(tr("Add Tag"));
  add->setObjectName("newTag");
  add->setAutoDefault(false);
  add->setToolTip(tr("Add the typed tag to the library dictionary. Asset files are not touched."));
  controls->addWidget(add);
  connect(add, &QPushButton::clicked, this, &TagManager::addTag);
  filter = new QComboBox;
  filter->setObjectName("managerFilter");
  filter->setAccessibleName(tr("Tag filter"));
  filter->addItems({tr("All tags"), tr("Not in dictionary"), tr("Synonyms"), tr("Unused"), tr("Mixed spellings")});
  controls->addWidget(filter);
  auto* refresh = new QPushButton(tr("Refresh"));
  refresh->setObjectName("managerRefresh");
  refresh->setAutoDefault(false);
  controls->addWidget(refresh);
  connect(refresh, &QPushButton::clicked, this, &TagManager::reload);
  layout->addLayout(top);
  hidden = info();
  hidden->setObjectName("hiddenTag");
  layout->addWidget(hidden);
  auto* body = new QHBoxLayout;
  layout->addLayout(body, 1);
  tree = new QTreeView;
  tree->setObjectName("managerList");
  tree->setUniformRowHeights(true);
  rules::styleView(tree);
  empty = rules::emptyHint(tree->viewport(), tr("No matches. Clear the search or add an entry."));
  tree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tree, &QWidget::customContextMenuRequested, this, [this](QPoint p) { contextMenu(tree, p); });
  tree->installEventFilter(this);
  tree->setSelectionBehavior(QAbstractItemView::SelectRows);
  tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
  tree->header()->setStretchLastSection(false);
  tree->setMinimumWidth(qMin(280, screen()->availableGeometry().width() * 2 / 5));
  model = new QStandardItemModel(this);
  auto* rows = new ManagerProxy(this);
  proxy = rows;
  proxy->setSourceModel(model);
  proxy->setRecursiveFilteringEnabled(true);
  proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
  proxy->setFilterRole(SearchTerms);
  proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
  tree->setModel(proxy);
  tree->header()->setSortIndicator(0, Qt::AscendingOrder);
  body->addWidget(tree, 1);
  body->setSpacing(rules::margin);
  scroll = new QScrollArea;
  scroll->setAccessibleName(tr("Selection details"));
  scroll->setMinimumWidth(qMin(qMax(215, fontMetrics().height() * 12),
                               screen()->availableGeometry().width() * 3 / 5 - 3 * rules::margin - 3));
  scroll->setMinimumHeight(7 * fontMetrics().height());
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* side = new QWidget;
  auto* column = new QVBoxLayout(side);
  column->setContentsMargins(0, 0, 4, 0);
  column->setSpacing(rules::gap);
  detail = info();
  QFont heading = detail->font();
  heading.setBold(true);
  detail->setFont(heading);
  detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  detail->setObjectName("managerDetails");
  auto* title = new QHBoxLayout;
  title->addWidget(detail, 1);
  button(title, "showAssets", tr("Show Assets"), [this] {
    if (selected.size() == 1) window->catalog->searchBar->showTag(selected.begin()->toStdString());
  });
  buttons["showAssets"]->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  column->addLayout(title);
  owners = info();
  owners->setObjectName("managerOwners");
  column->addWidget(owners);
  actions = new ActionPanel;
  auto* groups = new QVBoxLayout(actions);
  groups->setContentsMargins(0, 0, 0, 0);
  groups->addWidget(tagActions = createTags());
  groups->addWidget(categoryActions = createCategories());
  categoryActions->hide();
  groups->addWidget(fieldActions = createFields());
  fieldActions->hide();
  buttons["categoryAdd"]->hide();
  buttons["defineField"]->hide();
  actions->hide();
  // A wrapped heading can move the whole group after the scroll area has
  // computed its range. Include the last row in the range immediately.
  actions->installEventFilter(this);
  column->addWidget(actions);
  column->addStretch();
  scroll->setWidget(side);
  body->addWidget(scroll, 1);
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
    lastManagerSize = size();
    loading.request_stop();
    counting.request_stop();
    selecting.request_stop();
    if (window->manager == this) window->manager.clear();
    // A nested dialog lives on the stack of our own slot. Let it unwind first.
    auto* nested = QApplication::activeModalWidget();
    auto* outer = nested;
    while (outer && outer->parentWidget() != this) outer = outer->parentWidget();
    if (!outer) { deleteLater(); return; }
    connect(outer, &QObject::destroyed, this, &QObject::deleteLater);
    nested->close();
    if (outer != nested) outer->close();
  });
  arrange();
  connect(w->catalog->model, &AssetListModel::stale, this, &TagManager::reload);
  connect(w->drafts, &DraftQueue::committed, this, &TagManager::reload);
  connect(w->drafts, &DraftQueue::progress, this, &TagManager::updateActions);
  connect(w->drafts, &DraftQueue::changed, this, &TagManager::updateActions);
  connect(w->bulk, &BulkController::activityChanged, this, &TagManager::updateActions);
  connect(w->bulk, &BulkController::finished, this, &TagManager::reload);
  reload();
}

void TagManager::message(const QString& s) {
  notice->setText(s);
  notice->setVisible(!s.isEmpty());
}

void TagManager::resizeEvent(QResizeEvent* e) {
  QDialog::resizeEvent(e);
  arrange();
}

void TagManager::arrange() {
  const int available = width() - 3 * rules::margin;
  const int side = qMin(available - (width() * 2 + 4) / 5, qMax(300, fontMetrics().height() * 17));
  scroll->setMaximumWidth(qMax(1, side));
  scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  auto* title = static_cast<QBoxLayout*>(scroll->widget()->layout()->itemAt(0)->layout());
  title->setDirection(side < buttons["showAssets"]->sizeHint().width() + 10 * fontMetrics().height()
                          ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  auto* top = static_cast<QBoxLayout*>(controls->parent());
  top->setDirection(available < filter->sizeHint().width() + buttons["newTag"]->sizeHint().width() + 16 * fontMetrics().height()
                        ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

QString TagManager::writeError() const {
  if (window->options.safe) return tr("Safe mode. Viewing only.");
  if (!ready) return tr("Waiting for library values.");
  if (!values.writable || !window->config.writable) return tr("Read-only. Editing is disabled.");
  if (!window->drafts->editable() || writing || selectingAssets || window->bulk->busy())
    return tr("Another write is in progress. Try again when it finishes.");
  return {};
}
bool TagManager::writable() const { return writeError().isEmpty(); }

bool TagManager::validSelection(const QSet<QString>& original) const {
  return !loading.stop_requested() && writable() && original == selected && !selected.empty();
}

void TagManager::reload() {
  if (loading.stop_requested() || (window->manager && window->manager != this)) return;
  loading.request_stop();
  counting.request_stop();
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
  int scrollPosition = tree->verticalScrollBar()->value();
  auto previous = selected;
  QSet<QString> open;
  if (tree->rootIsDecorated()) {
    for (auto* item : model->findItems("*", Qt::MatchWildcard | Qt::MatchRecursive))
      if (tree->isExpanded(proxy->mapFromSource(item->index()))) open.insert(item->data(Identity).toString());
  }
  filter->setVisible(tab == 0);
  buttons["newTag"]->setVisible(tab == 0);
  buttons["categoryAdd"]->setVisible(tab == 1);
  buttons["defineField"]->setVisible(tab == 2);
  search->setPlaceholderText(tab ? (tab == 1 ? tr("Search categories") : tr("Search fields")) : tr("Search or type a new tag"));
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
  tree->setSortingEnabled(false);
  auto* root = model->invisibleRootItem();
  if (!tab) {
    model->setHorizontalHeaderLabels({tr("Tag"), tr("Notes"), tr("Assets")});
    for (const auto& [key, tag] : values.tags) {
      bool alias = !tag.canonical.empty();
      QStringList notes;
      if (alias) notes << tr("synonym of %1").arg(text(values.tags.at(tag.canonical).display));
      if (tag.spellings.size() > 1) notes << tr("%1 spellings").arg(tag.spellings.size());
      if (tag.dictionary && !tag.owners.active) notes << tr("dictionary, no assets");
      QStringList links;
      for (const auto& link : tag.links) links << text(values.tags.at(link).display);
      if (!links.isEmpty()) notes << links.join(", ");
      const int mask = 1 | (!alias && !tag.dictionary ? 2 : 0) | (alias || !tag.links.empty() ? 4 : 0) |
                       (!tag.owners.active ? 8 : 0) | (tag.spellings.size() > 1 ? 16 : 0);
      auto note = notes.join(" · ");
      auto* item = row(root, text(key), {text(tag.display), note, counts(tag.owners)}, mask, text(key));
      item->setAccessibleText(text(tag.display) + " " + note);
      item->setData(text(tag.display), Qt::UserRole);
      auto* cell = root->child(item->row(), 1);
      if (tag.spellings.size() > 1) cell->setForeground(rules::warningColor(tree->palette()));
      cell->setData(QString::number(alias ? 1 : tag.spellings.size() > 1 ? 2 : !links.empty() ? 3 :
                                   !note.isEmpty() ? 4 : 5) + note + text(key), Qt::UserRole);
      root->child(item->row(), 2)->setData(qlonglong(tag.owners.active), Qt::UserRole);
    }
  }
  if (tab == 1) {
    model->setHorizontalHeaderLabels({tr("Category"), tr("Notes"), tr("Here"), tr("With subcategories")});
    std::map<query::CategoryPath, QStandardItem*> parents;
    parents[{}] = root;
    for (const auto& [path, item] : values.categories) {
      auto prefix = path;
      prefix.pop_back();
      const auto name = text(path.back());
      QStringList notes;
      if (!item.display.empty() && name != text(item.display)) notes << tr("shown as “%1”").arg(text(item.display));
      if (item.dictionary && !item.branch.active && !item.branch.trash) notes << tr("library tree only");
      auto* first = row(parents.at(prefix), text(Json(path).dump()),
                        {name, notes.join(" · "), counts(item.direct), counts(item.branch)}, 1, text(item.display));
      first->setAccessibleText(name + " " + notes.join(" "));
      first->setData(qlonglong(item.position), Qt::UserRole);
      parents[path] = first;
    }
    model->setSortRole(Qt::UserRole);
    model->sort(0);
  }
  if (tab == 2) {
    model->setHorizontalHeaderLabels({tr("Name"), tr("Type"), tr("Unit"), tr("Assets")});
    for (const auto& [id, field] : values.fields) {
      const auto& def = field.definition;
      row(root, text(id), {text(def.value("name", "")), fieldTypeLabel(text(def.value("type", ""))), text(def.value("unit", "")),
                            counts(field.values)});
    }
    model->setSortRole(Qt::DisplayRole);
    model->sort(0);
  }
  if (model->columnCount()) {
    tree->header()->setMinimumSectionSize((tab == 1 ? 12 : 10) * tree->fontMetrics().averageCharWidth());
    if (!tab) {
      proxy->setSortRole(Qt::UserRole);
      if (tree->header()->sortIndicatorSection() < 0 || tree->header()->sortIndicatorSection() >= 3)
        tree->sortByColumn(0, Qt::AscendingOrder);
      tree->setSortingEnabled(true);
    } else proxy->sort(-1);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < model->columnCount(); ++i) tree->header()->setSectionResizeMode(i, i == 1 && tab != 2 ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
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
  tree->verticalScrollBar()->setValue(scrollPosition);
  revealRequested();
  guard.unblock();
  selection();
  if (ready) window->options.record("manager.counts");
}

QPushButton* TagManager::button(QBoxLayout* box, QString name, QString title, std::function<void()> clicked) {
  auto* b = new QPushButton(title);
  b->setObjectName(name);
  b->setAutoDefault(false);
  box->addWidget(b);
  connect(b, &QPushButton::clicked, this, std::move(clicked));
  return buttons[name] = b;
}

QPushButton* TagManager::more(QBoxLayout* box, const QString& id) {
  auto* b = new QPushButton(tr("More"));
  b->setAutoDefault(false);
  b->setObjectName(id);
  b->setMenu(menus[id] = new QMenu(b));
  b->menu()->setToolTipsVisible(true);
  b->installEventFilter(this);
  box->addWidget(b);
  buttons[id] = b;
  return b;
}

void TagManager::actionGroup(QStringList primary, QStringList secondary) {
  const auto id = QStringList{"tagMore", "categoryMore", "fieldMore"}.at(tabs->currentIndex());
  auto* menu = menus.value(id);
  buttons[id]->setVisible(!secondary.empty());
  menu->clear();
  for (auto key : secondary) {
    auto* b = buttons[key];
    b->hide();
    auto* a = menu->addAction(b->text(), b, &QPushButton::click);
    a->setObjectName(key);
    a->setEnabled(b->isEnabled());
    a->setToolTip(b->toolTip());
  }
  for (auto key : primary) buttons[key]->show();
  commands.append(primary);
  commands.append(secondary);
}

bool TagManager::eventFilter(QObject* watched, QEvent* e) {
  if (watched == actions && scroll->widget()) {
    if (e->type() == QEvent::Hide) scroll->widget()->setMinimumHeight(0);
    else if (e->type() == QEvent::Move || e->type() == QEvent::Resize || e->type() == QEvent::Show)
      scroll->widget()->setMinimumHeight(actions->geometry().bottom() + 1);
  }
  if (watched != actions && e->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(e);
    if (auto* b = qobject_cast<QPushButton*>(watched)) {
      if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Return || key->key() == Qt::Key_Space) {
        b->menu()->popup(b->mapToGlobal(QPoint(0, b->height())));
        return true;
      }
      return false;
    }
    if (key->key() == Qt::Key_Menu || (key->key() == Qt::Key_F10 && key->modifiers() == Qt::ShiftModifier)) {
      contextMenu(static_cast<QWidget*>(watched), {-1, -1});
      return true;
    }
  }
  return QDialog::eventFilter(watched, e);
}

void TagManager::contextMenu(QWidget* widget, QPoint p) {
  auto* view = qobject_cast<QAbstractItemView*>(widget);
  auto index = p.x() < 0 ? view->currentIndex() : view->indexAt(p);
  if (!index.isValid()) return;
  if (!view->selectionModel()->isSelected(index)) view->setCurrentIndex(index);
  const auto ids = view == tree ? commands : QStringList{"deprecateOption"};
  if (ids.empty() || (view != tree && !commands.contains("deprecateOption"))) return;
  auto* menu = new QMenu(view);
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->setToolTipsVisible(true);
  const auto original = selected;
  const auto option = options->currentIndex().data(Qt::UserRole);
  for (const auto& id : ids) {
    auto* b = buttons[id];
    auto* a = menu->addAction(b->text(), this, [this, original, option, id, b] {
      if (selected != original || !commands.contains(id)) return;
      if (id == "deprecateOption" && options->currentIndex().data(Qt::UserRole) != option) return;
      b->click();
    });
    a->setObjectName(id);
    a->setEnabled(b->isEnabled());
    a->setToolTip(b->toolTip());
  }
  menu->popup(view->viewport()->mapToGlobal(p.x() < 0 ? view->visualRect(index).center() : p));
}

void TagManager::edit(Request change, std::function<void()> saved, std::function<void(QString)> complete) {
  QPointer<rules::NameDialog> dialog = rules::NameDialog::pending(this);
  if (!writable()) {
    if (complete) complete(writeError());
    if (dialog) dialog->complete(writeError());
    return;
  }
  auto done = [self = QPointer<TagManager>(this), saved, dialog, complete](QString error) {
    if (!self) return;
    if (complete) complete(error);
    if (dialog) dialog->complete(error);
    self->writing = false;
    self->updateActions();
    if (!error.isEmpty()) { self->message(error); return; }
    self->reload();
    if (saved) saved();
  };
  if (!window->bulk->editLibrary(std::move(change), std::move(done))) {
    auto error = tr("Another write is in progress. Try again when it finishes.");
    if (complete) complete(error);
    if (dialog) dialog->complete(error);
    message(error);
    return;
  }
  writing = true;
  message(tr("Saving library changes…"));
  updateActions();
}

void TagManager::lookup(std::vector<Filter> filters, std::function<void(std::vector<Assets>)> done) {
  if (!writable()) { message(writeError()); return; }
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
  lookup({selectionFilter}, [this, original = selected, request = std::move(request)](std::vector<Assets> result) mutable {
    if (!validSelection(original)) return message(tr("This selection is no longer available."));
    request.ids = std::move(result.front().active);
    request.keptInTrash = result.front().trash.size();
    request.confirmed = true;
    window->bulk->reviewManager(std::move(request));
  });
}

QWidget* TagManager::createTags() {
  auto* panel = new ActionPanel;
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(0, 0, 0, 0);
  box->setSpacing(rules::gap);
  rules::addSection(box, tr("In this library"), tr("How the tag is listed and searched. Asset files stay as they are."));
  mainTag = new QComboBox;
  mainTag->setObjectName("mainTag");
  mainTag->setAccessibleName(tr("Main tag"));
  mainTag->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  mainTag->setMinimumContentsLength(5);
  box->addWidget(mainTag);
  auto* library = rowOf(box);
  button(library, "linkTags", tr("Link as Synonyms"), [this] {
    const auto main = mainTag->currentData().toString();
    const auto& label = values.tags.at(main.toStdString()).display;
    edit({"tag", "merge", keyFor(label) == main ? label : main.toStdString(), {{"tags", tagKeys(true)}}, {}, {}});
  });
  button(library, "tagAdd", tr("Add to Dictionary"), [this] {
    const auto key = selected.begin()->toStdString();
    edit({"tag", "dict-set", key, {{"display", values.tags.at(key).display}}, {}, {}});
  });
  button(library, "tagDisplay", tr("Change Label…"), [this] {
    const auto key = selected.begin()->toStdString();
    QStringList taken;
    for (const auto& [other, tag] : values.tags)
      if (other != key) taken << text(tag.display).trimmed();
    const auto& tag = values.tags.at(key);
    rules::requestName(this, "spelling", tr("Change Label"), tr("Display in library"), tr("Set"),
        text(tag.display), taken, tr("Another tag has this name."), [this, key](QString value) {
          if (!validSelection({text(key)}) || !values.tags.at(key).canonical.empty())
            return rules::NameDialog::pending(this)->complete(tr("This tag is no longer available."));
          edit({"tag", "dict-set", key, {{"display", value.toStdString()}}, {}, {}});
        }, !tag.dictionary);
  });
  button(library, "tagUnlink", tr("Remove Synonym…"), [this] { unlinkTag(); });
  button(library, "tagRemove", tr("Remove from Dictionary"), [this] {
    const auto key = selected.begin()->toStdString();
    if (!values.tags.at(key).links.empty() &&
        !rules::ask(this, "removeTag", tr("Remove from Dictionary"),
                    tr("Remove “%1” from the dictionary?").arg(text(values.tags.at(key).display)),
                    tr("Its synonym links will also be removed. Asset files stay unchanged."), tr("Remove"))) return;
    if (!validSelection({text(key)}) || !values.tags.at(key).dictionary) return;
    edit({"tag", "dict-remove", key, Json::object(), {}, {}});
  });
  more(library, "tagMore");
  assetSection(box);
  auto* file = rowOf(box);
  button(file, "replaceTags", tr("Replace…"), [this] { replaceTags(false); });
  button(file, "removeTags", tr("Remove…"), [this] {
    auto key = selected.begin()->toStdString();
    app::WindowBulk request;
    request.action = "tag.remove";
    request.args = {{"value", key}, {"require_value", true}};
    plan(std::move(request), {Filter::Kind::tags, {key}});
  });
  button(file, "unifyTags", tr("Unify Spelling…"), [this] { replaceTags(true); });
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
    const auto branch = values.categories.at(path).branch;
    owners->setText((branch.active == 1 ? tr("1 asset with subcategories") : tr("%1 assets with subcategories").arg(branch.active)) +
                    (branch.trash ? tr(" · %1 in Trash").arg(branch.trash) : QString()));
  }
  if (tabs->currentIndex() == 2 && !selected.empty()) {
    const auto field = currentField();
    const auto id = field.value("id", "");
    detail->setText(text(field.value("name", "")));
    QStringList lines{fieldTypeLabel(text(field.value("type", ""))),
                      values.fields.at(id).values.active == 1 ? tr("1 asset has a value") :
                      tr("%1 assets have a value").arg(values.fields.at(id).values.active)};
    if (auto trash = values.fields.at(id).values.trash) lines << tr("%1 in Trash").arg(trash);
    if (isPlugin(field)) lines << tr("Plugin field · view only");
    if (field.at("scopes") != Json::array({"asset"})) {
      QStringList scopes;
      for (const auto& scope : field.at("scopes"))
        scopes << (scope == "asset" ? tr("Asset") : scope == "group" ? tr("Group") : tr("File"));
      lines << scopes.join(", ");
    }
    owners->setText(lines.join(" · "));
    QSignalBlocker blocker(options);
    auto selectedCode = options->currentIndex().data(Qt::UserRole);
    auto offset = options->verticalScrollBar()->value();
    options->clear();
    for (const auto& option : field.value("options", Json::array())) {
      auto label = text(option.value("label", ""));
      auto code = text(option.value("id", ""));
      const bool deprecated = option.value("deprecated", false);
      auto* item = new QListWidgetItem(deprecated ? tr("%1 (deprecated)").arg(label) : label, options);
      item->setToolTip(plainTip(code));
      item->setData(Qt::UserRole, code);
      item->setData(Qt::UserRole + 1, deprecated);
      if (code == selectedCode) options->setCurrentItem(item);
    }
    if (!options->currentItem()) options->setCurrentRow(0);
    options->verticalScrollBar()->setValue(offset);
    propagation->setVisible(!suggestPropagation.empty() && id == suggestPropagation);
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
  buttons["showAssets"]->setText(tr("Show Assets"));
  updateActions();
  auto* w = window;
  auto token = counting.get_token();
  if (keys.size() == 1) {
    detail->setText(text(tag.display));
    if (!tag.canonical.empty()) detail->setText(tr("%1 · synonym of %2").arg(text(tag.display), text(values.tags.at(tag.canonical).display)));
    owners->setText((tag.owners.active == 1 ? tr("1 asset with this tag") : tr("%1 assets with this tag").arg(tag.owners.active)) +
                    (tag.owners.trash ? tr(" · %1 in Trash").arg(tag.owners.trash) : QString()));
    if (tag.links.empty() && tag.canonical.empty()) {
      buttons["showAssets"]->setText(tag.owners.active == 1 ? tr("Show 1 Asset") : tr("Show %1 Assets").arg(tag.owners.active));
      arrange();
      return;
    }
  } else {
    detail->setText(tr("%1 tags selected").arg(keys.size()));
    owners->setText(tr("Counting distinct assets…"));
  }
  w->libraryWorker.start([w, self = QPointer<TagManager>(this), token, keys,
                          root = w->libraryPath.toStdU16String(), direct = tag.owners.active, trash = tag.owners.trash] {
    if (token.stop_requested()) return;
    auto reader = query::Service::open(root);
    QString summary, show;
    if (reader && keys.size() == 1) {
      auto count = reader->count({{"v", 1}, {"where", {{"field", "tag"}, {"op", "eq"}, {"value", keys[0]}}}},
                                 {token, {}});
      if (count) {
        auto n = count->at("count").get<qint64>();
        show = n == 1 ? tr("Show 1 Asset") : tr("Show %1 Assets").arg(n);
        const auto extra = qMax<qint64>(0, n - direct);
        if (!extra) summary = direct == 1 ? tr("1 asset with this tag") : tr("%1 assets with this tag").arg(direct);
        else summary = (direct == 1 ? tr("1 asset with this tag, %1 more with synonyms") :
                        tr("%1 assets with this tag, %2 more with synonyms").arg(direct)).arg(extra);
        if (trash) summary += tr(" · %1 in Trash").arg(trash);
      }
    } else if (reader) {
      auto ids = reader->manager_assets({Filter::Kind::tags, keys}, {token, {}});
      if (ids) summary = counts({std::int64_t(ids->active.size()), std::int64_t(ids->trash.size())});
    }
    QMetaObject::invokeMethod(w, [self, token, summary, show, keys] {
      if (!self || token.stop_requested()) return;
      if (keys.size() > 1 && !summary.isEmpty()) {
        self->detail->setText(tr("%1 tags selected · %2 assets").arg(keys.size()).arg(summary));
        self->owners->clear();
      } else self->owners->setText(summary.isEmpty() ? tr("Count unavailable") : summary);
      if (!show.isEmpty()) self->buttons["showAssets"]->setText(show);
      self->arrange();
    });
  });
}

void TagManager::updateActions() {
  bool one = selected.size() == 1;
  bool many = selected.size() > 1;
  bool tags = tabs->currentIndex() == 0;
  const query::ManagedTag* tag = tags && one && values.tags.contains(selected.begin()->toStdString()) ?
                               &values.tags.at(selected.begin()->toStdString()) : nullptr;
  const auto reason = writeError();
  const bool can = reason.isEmpty();
  commands.clear();
  empty->setVisible(ready && !proxy->rowCount());
  actions->setVisible(!selected.isEmpty());
  for (auto* b : buttons) b->setToolTip(reason);
  // The key decides whether a tag exists. Similar rows do not block a new one.
  const auto typed = tags ? keyFor(search->text().toStdString()) : QString();
  const auto known = values.tags.find(typed.toStdString());
  buttons["newTag"]->setEnabled(can && !typed.isEmpty() && known == values.tags.end());
  if (can) buttons["newTag"]->setToolTip(typed.isEmpty() ? tr("Type a new tag first.") :
      known != values.tags.end() ? tr("This tag already exists.") : tr("Add this tag to the library dictionary."));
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
  if (tabs->currentIndex() == 1 && values.categories.contains(path)) {
    const auto& item = values.categories.at(path);
    actionGroup({"categoryEdit"}, item.dictionary ? QStringList{"categoryRemove"} : QStringList{});
    categoryFiles->setVisible(item.branch.active > 0);
    noAssets->setVisible(!item.branch.active && !item.branch.trash);
    if (item.branch.active) commands << "categoryMove";
  }
  buttons["defineField"]->setEnabled(can);
  const auto field = currentField();
  if (!field.empty()) {
    bool user = !isPlugin(field);
    bool choices = field.value("type", "").ends_with("enum");
    bool clear = std::ranges::find(field.at("scopes"), "asset") != field.at("scopes").end();
    fieldActions->setVisible(user);
    options->setVisible(choices);
    optionsTitle->setVisible(choices);
    buttons["addOption"]->setVisible(choices);
    buttons["clearField"]->setVisible(clear);
    for (auto id : {"renameField", "undefineField", "propagateField", "clearField", "addOption", "deprecateOption"})
      buttons[id]->setEnabled(can && user);
    buttons["addOption"]->setEnabled(can && user && choices);
    bool active = choices && options->currentItem() && !options->currentIndex().data(Qt::UserRole + 1).toBool();
    buttons["deprecateOption"]->setEnabled(can && user && active);
    if (user) {
      QStringList secondary;
      if (active) secondary << "deprecateOption";
      secondary << "undefineField";
      actionGroup({"renameField"}, secondary);
      if (choices) commands << "addOption";
      commands << "propagateField";
      if (clear) commands << "clearField";
    }
  }
  auto* show = buttons["showAssets"];
  show->setVisible(tag);
  show->setEnabled(tag && ready);
  show->setToolTip(ready ? QString() : tr("Waiting for library values."));
  if (!tags) { arrange(); return; }
  mainTag->setVisible(many);
  for (auto id : {"tagAdd", "tagDisplay", "tagRemove", "tagUnlink", "linkTags", "replaceTags", "removeTags", "unifyTags"}) {
    buttons[id]->setEnabled(can && (tag || many));
  }
  if (!tag && !many) return;
  QStringList primary, secondary;
  if (many) primary << "linkTags";
  else {
    commands << "showAssets";
    if (!tag->canonical.empty()) primary << "tagUnlink";
    else if (!tag->dictionary) {
      primary << "tagAdd";
      secondary << "tagDisplay";
    } else {
      primary << "tagDisplay";
      if (!tag->links.empty()) secondary << "tagUnlink";
      buttons["tagRemove"]->setText(tag->links.empty() ? tr("Remove from Dictionary") : tr("Remove from Dictionary…"));
      secondary << "tagRemove";
    }
  }
  for (auto id : {"tagAdd", "tagDisplay", "tagRemove", "tagUnlink", "linkTags"})
    buttons[id]->setVisible(primary.contains(id));
  actionGroup(primary, secondary);
  buttons["replaceTags"]->setText(many ? tr("Replace with Main…") : tr("Replace…"));
  commands << "replaceTags";
  buttons["removeTags"]->setVisible(tag);
  buttons["unifyTags"]->setVisible(tag && tag->spellings.size() > 1);
  if (tag) {
    commands << "removeTags";
    if (tag->spellings.size() > 1) commands << "unifyTags";
  }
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
  const auto key = selected.begin()->toStdString();
  const auto tag = values.tags.at(key);
  Form form(this, "unlink", tr("Remove Synonym"), tr("Remove"));
  auto* choices = new QComboBox;
  choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  auto links = tag.links;
  if (!tag.canonical.empty()) links = {tag.canonical};
  for (const auto& other : links) choices->addItem(text(values.tags.at(other).display), text(other));
  auto* prompt = info();
  prompt->setText(tr("Remove the synonym link with “%1”? Asset files stay unchanged.").arg(text(tag.display)));
  form.rows->addRow(prompt);
  form.rows->addRow(tr("Other tag"), choices);
  form.submit->setDefault(false);
  form.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->setDefault(true);
  form.validate = [&] {
    const auto other = choices->currentData().toString().toStdString();
    if (!validSelection({text(key)}) || values.tags.at(key).links != tag.links ||
        values.tags.at(key).canonical != tag.canonical) return form.fail(tr("This link is no longer available."));
    edit({"tag", "alias-remove", tag.canonical.empty() ? key : other,
          {{"alias", tag.canonical.empty() ? other : key}}, {}, {}}, {}, form.saving());
  };
  form.run();
}

void TagManager::replaceTags(bool unify, QString initial) {
  const auto original = selected;
  const bool multi = selected.size() > 1;
  auto keys = tagKeys(multi);
  auto main = mainTag->currentData().toString();
  const auto tag = values.tags.at(keys.front());
  const auto destination = values.tags.at(main.toStdString()).display;
  std::string to;
  bool link = false, switchForm = false;
  {
    Form form(this, unify ? "unifySpelling" : "replaceTag",
              unify ? tr("Unify Spelling") : multi ? tr("Replace with Main") :
              tag.owners.active == 1 ? tr("Replace “%1” on 1 asset").arg(text(tag.display)) :
              tr("Replace “%1” on %2 assets").arg(text(tag.display), QString::number(tag.owners.active)), tr("Review Changes…"));
    auto* target = form.input("tagDestination", multi ? tr("Main tag") : unify ? tr("Spelling") : tr("New tag"),
                              multi ? text(destination) : initial);
    target->setReadOnly(multi);
    if (unify) {
      auto* list = new QListWidget;
      list->setAccessibleName(tr("Spellings and asset counts"));
      list->setFocusPolicy(Qt::StrongFocus);
      for (const auto& [name, count] : tag.spellings) {
        auto* item = new QListWidgetItem(tr("%1 · %2").arg(text(name), counts(count)), list);
        item->setData(Qt::UserRole, text(name));
      }
      form.rows->insertRow(0, list);
      connect(list, &QListWidget::itemClicked, target, [target](QListWidgetItem* item) {
        target->setText(item->data(Qt::UserRole).toString());
      });
      connect(list, &QListWidget::currentItemChanged, target, [target, list](QListWidgetItem* item) {
        if (item && list->hasFocus()) target->setText(item->data(Qt::UserRole).toString());
      });
    } else if (!multi) {
      QStringList names;
      for (const auto& [key, item] : values.tags)
        if (key != keys.front()) names << (keyFor(item.display) == text(key) ? text(item.display) : text(key));
      auto* completer = new QCompleter(names, target);
      completer->setCaseSensitivity(Qt::CaseInsensitive);
      target->setCompleter(completer);
    }
    QCheckBox* keep = nullptr;
    if (!unify) {
      keep = new QCheckBox(multi ? tr("Keep the other tags as synonyms") :
                           tr("Keep “%1” as a synonym").arg(text(tag.display).replace("&", "&&")));
      keep->setObjectName("keepSynonym");
      keep->setChecked(true);
      form.rows->addRow(keep);
    }
    auto* error = form.error;
    auto openSpelling = [&] {
      if (!validSelection(original)) return form.fail(tr("This tag is no longer available."));
      initial = target->text();
      switchForm = true;
      form.accept();
    };
    connect(error, &QLabel::linkActivated, &form, openSpelling);
    for (auto key : {Qt::Key_Enter, Qt::Key_Return}) {
      auto* follow = new QShortcut(QKeySequence(key), error);
      follow->setContext(Qt::WidgetShortcut);
      connect(follow, &QShortcut::activated, &form, openSpelling);
    }
    connect(target, &QLineEdit::textChanged, error, &QWidget::hide);
    form.validate = [&] {
      error->setTextInteractionFlags(Qt::NoTextInteraction);
      error->setAccessibleName({});
      error->setTextFormat(Qt::PlainText);
      if (!validSelection(original) || mainTag->currentData().toString() != main)
        return form.fail(tr("This selection is no longer available."));
      to = target->text().toStdString();
      if (multi && keyFor(to) != main) to = main.toStdString();
      auto key = keyFor(to);
      if (key.isEmpty()) return form.fail(tr("Enter a tag."), target);
      if (unify) {
        if (key != text(keys.front())) return form.fail(tr("Enter a spelling of the same tag."), target);
        const auto& spellings = values.tags.at(keys.front()).spellings;
        if (spellings.size() == 1 && spellings.contains(to)) return form.fail(tr("This spelling is already in use."), target);
      } else if (key == text(keys.front())) {
        error->setTextFormat(Qt::RichText);
        error->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard | Qt::LinksAccessibleByMouse);
        error->setAccessibleName(tr("Unify Spelling"));
        form.fail(tr("This is the same tag. Use <a href=\"unify\" style=\"color:%1\">Unify Spelling</a> instead.")
                      .arg(rules::warningColor(error->palette()).name()), target);
        QWidget::setTabOrder(target, error);
        return;
      }
      link = keep && keep->isChecked();
      form.accept();
    };
    if (!form.run()) return;
  }
  if (switchForm) return replaceTags(true, initial);
  std::vector<Filter> filters;
  for (const auto& k : keys)
    filters.push_back({unify ? Filter::Kind::other_spellings : Filter::Kind::tags, {k}, to});
  lookup(std::move(filters), [this, keys, to, link, original](std::vector<Assets> results) {
    if (!validSelection(original)) return message(tr("This selection is no longer available."));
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
QString pathLabel(const query::CategoryPath& path) {
  if (path.empty()) return TagManager::tr("Top level");
  QStringList parts;
  for (const auto& part : path) parts << text(part);
  return parts.join(" / ");
}

QPushButton* moreOptions(Form& form, QWidget* content) {
  auto* toggle = new QPushButton(TagManager::tr("More Options"));
  toggle->setObjectName("moreOptions");
  toggle->setCheckable(true);
  toggle->setAutoDefault(false);
  toggle->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  form.rows->addRow(toggle);
  form.rows->addRow(content);
  content->hide();
  QObject::connect(toggle, &QPushButton::toggled, &form, [content, &form](bool open) {
    content->setVisible(open);
    rules::sizeToContents(form);
  });
  return toggle;
}
}  // namespace

std::vector<std::string> TagManager::currentPath() const {
  if (tabs->currentIndex() != 1 || selected.isEmpty()) return {};
  auto path = Json::parse(selected.begin()->toStdString(), nullptr, false);
  return path.is_array() ? path.get<query::CategoryPath>() : query::CategoryPath{};
}

QWidget* TagManager::createCategories() {
  auto* panel = new ActionPanel;
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(0, 0, 0, 0);
  box->setSpacing(rules::gap);
  auto* add = button(controls, "categoryAdd", tr("Add Category…"), [this] { editPath(PathMode::Add); });
  controls->insertWidget(1, add);
  rules::addSection(box, tr("In this library"), tr("Asset files stay as they are."));
  auto* library = rowOf(box);
  button(library, "categoryEdit", tr("Label and Order…"), [this] { editPath(PathMode::Edit); });
  button(library, "categoryRemove", tr("Remove from Tree"), [this] {
    edit({"category", "tree-remove", {}, {{"path", currentPath()}}, {}, {}});
  })->hide();
  more(library, "categoryMore");
  noAssets = info();
  noAssets->setText(tr("No assets use this category."));
  box->addWidget(noAssets);
  categoryFiles = new QWidget;
  auto* files = new QVBoxLayout(categoryFiles);
  rules::applySpacing(files, 0);
  // A section draws its separator only when something precedes it.
  files->addSpacing(0);
  assetSection(files);
  button(rowOf(files), "categoryMove", tr("Rename or Move…"), [this] { editPath(PathMode::Move); });
  box->addWidget(categoryFiles);
  return panel;
}

void TagManager::editPath(PathMode mode) {
  const bool add = mode == PathMode::Add, move = mode == PathMode::Move;
  const auto source = currentPath();
  const auto original = selected;
  Form form(this, add ? "category" : move ? "move" : "editCategory",
            add ? tr("Add Category") : move ? tr("Rename or Move") : tr("Label and Order"),
            add ? tr("Add") : move ? tr("Review Changes…") : tr("Save"));
  auto parent = source;
  if (move) parent.pop_back();
  auto* preview = info();
  preview->setObjectName("categoryPreview");
  QLineEdit *name = nullptr, *inside = nullptr, *display = nullptr;
  QSpinBox* order = nullptr;
  bool resolved = true;
  auto destination = [&] {
    auto path = parent;
    if (name) path.push_back(name->text().toStdString());
    return path;
  };
  auto update = [&] {
    auto label = pathLabel(destination());
    if (!resolved) label.clear();
    else if (move && values.categories.contains(source)) {
      auto count = values.categories.at(source).branch.active;
      label = count == 1 ? tr("%1 → %2 · 1 asset").arg(pathLabel(source), label) :
                          tr("%1 → %2 · %3 assets").arg(pathLabel(source), label, QString::number(count));
    }
    preview->setText(label);
  };
  using Path = query::CategoryPath;
  std::vector<Path> paths{{}};
  QStringList labels{pathLabel({})};
  if (add || move) {
    name = form.input("categoryName", tr("Name"), move ? text(source.back()) : QString());
    name->selectAll();
    auto* container = new QWidget;
    auto* line = new QHBoxLayout(container);
    rules::applySpacing(line, 0);
    inside = new QLineEdit(pathLabel(parent));
    inside->setObjectName("categoryInside");
    inside->setAccessibleName(tr("Inside"));
    line->addWidget(inside);
    auto* choose = new QPushButton(tr("Choose…"));
    choose->setObjectName("chooseCategory");
    choose->setAutoDefault(false);
    line->addWidget(choose);
    form.rows->addRow(tr("Inside"), container);
    for (const auto& [path, item] : values.categories) {
      paths.push_back(path);
      labels << pathLabel(path);
    }
    auto* matches = new QCompleter(labels, inside);
    matches->setCaseSensitivity(Qt::CaseInsensitive);
    matches->setFilterMode(Qt::MatchContains);
    inside->setCompleter(matches);
    connect(name, &QLineEdit::textChanged, &form, update);
    connect(inside, &QLineEdit::textChanged, &form, [&](const QString& value) {
      resolved = labels.count(value) == 1;
      if (resolved) parent = paths[labels.indexOf(value)];
      update();
    });
    connect(choose, &QPushButton::clicked, &form, [&] {
      Form picker(&form, "chooseInside", tr("Choose Category"), tr("Choose"));
      auto* view = new QTreeWidget;
      view->setAccessibleName(tr("Inside"));
      view->setHeaderHidden(true);
      rules::styleView(view);
      picker.rows->addRow(view);
      std::map<Path, QTreeWidgetItem*> nodes;
      for (size_t i = 0; i < paths.size(); ++i) {
        auto prefix = paths[i];
        if (i) prefix.pop_back();
        auto* item = new QTreeWidgetItem(i ? nodes.at(prefix) : view->invisibleRootItem(),
                                         {i ? text(paths[i].back()) : labels.front()});
        item->setData(0, Qt::UserRole, int(i));
        nodes.emplace(paths[i], item);
        if (paths[i] == parent) view->setCurrentItem(item);
      }
      view->expandAll();
      picker.validate = [&] { if (view->currentItem()) picker.accept(); };
      connect(view, &QTreeWidget::itemDoubleClicked, &picker, &QDialog::accept);
      if (!picker.run()) return;
      auto index = view->currentItem()->data(0, Qt::UserRole).toInt();
      inside->setText(labels.at(index));
      parent = paths[index];
      resolved = true;
      update();
    });
  }
  if (!move) {
    auto* fields = form.rows;
    if (add) {
      auto* extra = new QWidget;
      fields = new QFormLayout(extra);
      rules::applySpacing(fields, 0);
      moreOptions(form, extra);
    }
    display = new QLineEdit;
    display->setObjectName("categoryDisplay");
    fields->addRow(tr("Label"), display);
    order = new QSpinBox;
    order->setObjectName("categoryOrder");
    order->setRange(0, std::numeric_limits<int>::max());
    fields->addRow(tr("Order"), order);
    if (!add) {
      const auto& item = values.categories.at(source);
      display->setText(text(item.display));
      order->setValue(int(std::min<std::int64_t>(order->maximum(), item.position)));
    }
  }
  form.rows->addRow(preview);
  update();
  auto valid = [&] {
    return writable() && (source.empty() || validSelection(original)) &&
           (parent.empty() || values.categories.contains(parent));
  };
  form.validate = [&] {
    if (name && name->text().trimmed().isEmpty()) return form.fail(tr("Enter a name."), name);
    if (!resolved) return form.fail(tr("Choose an existing category or Top level."), inside);
    if (!valid()) return form.fail(tr("This category is no longer available."));
    const auto path = destination();
    auto it = values.categories.find(path);
    if (move) {
      if (path == source) return form.fail(tr("The path has not changed."), name);
      if (path.size() > source.size() && std::equal(source.begin(), source.end(), path.begin()))
        return form.fail(tr("A branch cannot move into itself or a descendant."), inside);
      if (it != values.categories.end()) {
        const auto count = it->second.branch;
        if (!rules::ask(&form, "merge", tr("Merge Branches"),
            tr("Merge “%1” into “%2”?").arg(pathLabel(source), pathLabel(path)),
            tr("The destination contains %Ln assets. Duplicate paths will be removed. You can review the changes first.",
               nullptr, int(count.active)) +
            (count.trash ? tr(" Also in Trash: %Ln.", nullptr, int(count.trash)) : QString()), tr("Merge…"))) return;
        if (!valid() || !values.categories.contains(path)) return form.fail(tr("This category is no longer available."));
      }
      return form.accept();
    }
    if (add && it != values.categories.end() && it->second.dictionary)
      return form.fail(tr("This category already exists."), name);
    edit({"category", "tree-set", {}, {{"path", path}, {"position", order->value()},
          {"display", display->text().isEmpty() ? path.back() : display->text().toStdString()}}, {}, {}},
         [this, path] { requested = text(Json(path).dump()); }, form.saving());
  };
  if (!form.run() || !move || !valid()) return;
  app::WindowBulk request;
  request.action = "category.replace";
  request.args = {{"value", source}, {"branch_to", destination()}};
  plan(std::move(request), {Filter::Kind::branch, source});
}

QWidget* TagManager::createFields() {
  auto* panel = new ActionPanel;
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(0, 0, 0, 0);
  box->setSpacing(rules::gap);
  auto* add = button(controls, "defineField", tr("Add Field…"), [this] { defineField(); });
  controls->insertWidget(1, add);
  rules::addSection(box, tr("In this library"), tr("Asset files stay as they are."));
  auto* library = rowOf(box);
  button(library, "renameField", tr("Rename…"), [this] {
    auto definition = currentField();
    QStringList taken;
    for (const auto& [id, field] : values.fields)
      if (id != definition.value("id", "")) taken << text(field.definition.value("name", "")).trimmed();
    rules::requestName(this, "renameField", tr("Rename Field"), tr("Field name"), tr("Rename"),
        text(definition.value("name", "")), taken, tr("Another field has this name."),
        [this, definition](QString name) mutable {
          if (definition != currentField()) return rules::NameDialog::pending(this)->complete(tr("This field has changed."));
          definition["name"] = name.toStdString();
          updateField(definition);
        });
  });
  more(library, "fieldMore");
  optionsTitle = new QLabel(tr("Options"));
  box->addWidget(optionsTitle);
  options = new QListWidget;
  options->setObjectName("fieldOptions");
  options->setAccessibleName(tr("Options"));
  options->setWordWrap(true);
  options->setMaximumHeight(6 * options->fontMetrics().height());
  options->setMinimumHeight(3 * options->fontMetrics().height());
  rules::styleView(options);
  options->installEventFilter(this);
  options->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(options, &QWidget::customContextMenuRequested, this, [this](QPoint p) { contextMenu(options, p); });
  connect(options, &QListWidget::currentRowChanged, this, &TagManager::updateActions);
  box->addWidget(options);
  button(rowOf(box), "addOption", tr("Add Option…"), [this] { changeOption(false); });
  button(box, "deprecateOption", tr("Deprecate…"), [this] { changeOption(true); })->hide();
  button(box, "undefineField", tr("Remove Definition…"), [this] {
    auto definition = currentField();
    if (!rules::ask(this, "removeField", tr("Remove Definition"),
        tr("Remove the definition of “%1”?").arg(text(definition.value("name", ""))),
        tr("The library definition will be removed. Values and definitions in assets will stay."), tr("Remove"))) return;
    if (definition != currentField()) return message(tr("This field has changed."));
    edit({"field", "undefine", definition.value("id", ""), Json::object(), {}, {}});
  })->hide();
  assetSection(box);
  propagation = info();
  propagation->setText(tr("Library definition saved. Update the definitions embedded in assets?"));
  box->addWidget(propagation);
  auto* files = rowOf(box);
  button(files, "propagateField", tr("Update Definition…"), [this] { fieldPlan(false); });
  button(files, "clearField", tr("Clear Values…"), [this] { fieldPlan(true); });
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

bool addOption(auto& entries, const QString& input, QString& error) {
  const auto label = input.trimmed();
  if (label.isEmpty()) {
    error = TagManager::tr("Enter an option label.");
    return false;
  }
  QSet<QString> used;
  for (const auto& item : entries) {
    if (!item.value("deprecated", false) && text(item.value("label", "")) == label) {
      error = TagManager::tr("An active option already has this label.");
      return false;
    }
    used.insert(text(item.value("id", "")));
  }
  QString id = label;
  for (int suffix = 2; used.contains(id); ++suffix) id = label + "-" + QString::number(suffix);
  entries.push_back({{"id", id.toStdString()}, {"label", label.toStdString()}});
  return true;
}
}  // namespace

QString fieldTypeLabel(const QString& code) {
  for (const auto& [key, title] : fieldTypes()) if (code == key) return title;
  return code;
}

void TagManager::defineField() {
  Form form(this, "addField", tr("Add Field"), tr("Add"));
  auto* name = form.input("fieldName", tr("Name"));
  auto* type = new QComboBox;
  type->setObjectName("fieldType");
  for (const auto& [code, title] : fieldTypes()) type->addItem(title, code);
  form.rows->addRow(tr("Type"), type);
  auto* dimension = form.input("fieldMeasures", tr("Measures"));
  auto* unit = form.input("fieldUnit", tr("Unit"));
  auto* option = form.input("firstOption", tr("First option"));
  const QMap<QString, QString> dimensions{
      {tr("Dimensionless"), "dimensionless"}, {tr("Length"), "length"}, {tr("Area"), "area"},
      {tr("Volume"), "volume"}, {tr("Mass"), "mass"}, {tr("Time"), "time"},
      {tr("Temperature"), "temperature"}, {tr("Temperature interval"), "temperature_interval"},
      {tr("Speed"), "speed"}, {tr("Acceleration"), "acceleration"}, {tr("Force"), "force"},
      {tr("Pressure"), "pressure"}, {tr("Energy"), "energy"}, {tr("Power"), "power"},
      {tr("Frequency"), "frequency"}, {tr("Angle"), "angle"}};
  QStringList measures = dimensions.keys(), units{"mm", "cm", "g", "kg", "Cel"};
  for (const auto& [id, field] : values.fields) {
    const auto key = text(field.definition.value("dimension", ""));
    const auto code = text(field.definition.value("unit", ""));
    if (!key.isEmpty() && !dimensions.values().contains(key)) measures << key;
    if (!code.isEmpty()) units << code;
  }
  measures.removeDuplicates();
  units.removeDuplicates();
  dimension->setCompleter(new QCompleter(measures, dimension));
  dimension->completer()->setCaseSensitivity(Qt::CaseInsensitive);
  unit->setCompleter(new QCompleter(units, unit));
  auto* scopes = new QWidget;
  auto* line = new QHBoxLayout(scopes);
  rules::applySpacing(line, 0);
  auto* toggle = moreOptions(form, scopes);
  line->addWidget(new QLabel(tr("Scopes")));
  auto* asset = new QCheckBox(tr("Asset"));
  asset->setChecked(true);
  auto* group = new QCheckBox(tr("Group"));
  auto* file = new QCheckBox(tr("File"));
  for (auto* scope : {asset, group, file}) {
    line->addWidget(scope);
    connect(scope, &QCheckBox::toggled, &form, [=] {
      QStringList selectedScopes;
      for (auto* item : {asset, group, file}) if (item->isChecked()) selectedScopes << item->text();
      toggle->setText(selectedScopes == QStringList{tr("Asset")} ? tr("More Options") :
                      tr("More Options · %1").arg(selectedScopes.isEmpty() ? tr("No scopes") : selectedScopes.join(", ")));
    });
  }
  auto number = [type] { return type->currentData() == "integer" || type->currentData() == "decimal"; };
  auto list = [type] { return type->currentData().toString().endsWith("enum"); };
  auto configure = [&] {
    form.error->hide();
    form.rows->setRowVisible(dimension, number());
    form.rows->setRowVisible(unit, number());
    form.rows->setRowVisible(option, list());
    rules::sizeToContents(form);
  };
  connect(type, &QComboBox::currentIndexChanged, &form, configure);
  connect(toggle, &QPushButton::toggled, &form, configure);
  configure();
  form.validate = [&] {
    if (name->text().trimmed().isEmpty()) return form.fail(tr("Enter a name."), name);
    Json def = {{"name", name->text().trimmed().toStdString()}, {"type", type->currentData().toString().toStdString()},
                {"scopes", Json::array()}};
    if (asset->isChecked()) def["scopes"].push_back("asset");
    if (group->isChecked()) def["scopes"].push_back("group");
    if (file->isChecked()) def["scopes"].push_back("file");
    if (def["scopes"].empty()) {
      toggle->setChecked(true);
      return form.fail(tr("Choose at least one scope."), asset);
    }
    if (number()) {
      auto key = dimension->text();
      if (!key.isEmpty()) def["dimension"] = dimensions.value(key, key).toStdString();
      if (!unit->text().isEmpty()) def["unit"] = unit->text().toStdString();
    }
    if (list()) {
      QString error;
      def["options"] = Json::array();
      if (!addOption(def["options"], option->text(), error)) return form.fail(error, option);
    }
    edit({"field", "define", {}, {{"value", def}}, {}, {}}, {}, form.saving());
  };
  form.run();
}

void TagManager::updateField(query::Json definition, std::function<void(QString)> complete) {
  const auto id = definition.value("id", "");
  edit({"field", "update", id, {{"value", definition}}, {}, {}}, [this, id] {
    requested = text(id);
    suggestPropagation = id;
  }, std::move(complete));
}

void TagManager::changeOption(bool deprecate) {
  auto original = currentField();
  if (deprecate) {
    const auto id = options->currentIndex().data(Qt::UserRole).toString();
    if (!rules::ask(this, "deprecate", tr("Deprecate Option"),
        tr("Deprecate “%1”?").arg(options->currentIndex().data().toString()),
        tr("Assets keep their current value. This cannot be undone."), tr("Deprecate"))) return;
    if (original != currentField() || options->currentIndex().data(Qt::UserRole) != id)
      return message(tr("This option has changed."));
    for (auto& item : original["options"])
      if (item.at("id") == id.toStdString()) item["deprecated"] = true;
    updateField(original);
    return;
  }
  Form form(this, "addOption", tr("Add Option"), tr("Add"));
  auto* label = form.input("optionLabel", tr("Label"));
  form.validate = [&] {
    if (original != currentField()) return form.fail(tr("This field has changed."));
    auto def = original;
    if (!def.contains("options")) def["options"] = Json::array();
    QString error;
    if (!addOption(def["options"], label->text(), error)) return form.fail(error, label);
    updateField(def, form.saving());
  };
  form.run();
}
