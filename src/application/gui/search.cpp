#include "translations.hpp"
#include "search.hpp"
#include "connections.hpp"
#include "catalog.hpp"
#include "inspector.hpp"
#include "window.hpp"
#include "bulk_controller.hpp"
#include "am/application/catalog_session.hpp"
#include "am/application/metadata_service.hpp"
#include "am/application/window_owner.hpp"
#include "am/foundation/tag_key.hpp"
#include <QApplication>
#include <QEventLoop>
#include <QDir>
#include <QTextDocument>
#include <QRegularExpression>
#include <QClipboard>
#include <QCompleter>
#include <QComboBox>
#include <QShortcut>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QScrollArea>
#include <QStringListModel>
#include <QStyle>
#include <QStyleOptionMenuItem>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using search::display;
using search::expression;
namespace core = am::catalog::query;
namespace {
using Json = search::Json;
using Item = QTreeWidgetItem;
using Session = app::CatalogSession;
using Request = am::metadata::Request;
Json emptyQuery() { return {{"v", 1}, {"where", nullptr}}; }
Json leaf(const std::string& field, const Json& v) { return {{"field", field}, {"op", "eq"}, {"value", v}}; }
template <class T>
T take(am::Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
// A dictionary label can be unrelated to the key used by the predicate.
const Json& facetValue(const Json& row) {
  return row.contains("key") && row.at("key") != "" ? row.at("key") : row.at("value");
}
bool sameTerm(const Json& left, const Json& right) {
  if (left == right) return true;
  if (left.at("field") != "tag" || right.at("field") != "tag") return false;
  return take(am::unicode::tag_search_key(left.at("value").get_ref<const std::string&>())) ==
         take(am::unicode::tag_search_key(right.at("value").get_ref<const std::string&>()));
}
Json andNode(Json a, Json b) {
  if (a.is_null()) return b;
  if (b.is_null()) return a;
  return {{"all", Json::array({a, b})}};
}
QString message(const am::Error& e) { return guiMessage(e); }
QLabel* plain(const char* name) {
  auto* w = new QLabel;
  w->setObjectName(name);
  w->setTextFormat(Qt::PlainText);
  w->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  w->setWordWrap(true);
  return w;
}
// Qt exposes QAction::text as the accessible name. Keep its section there,
// but draw the shorter label under the visible section heading.
class StateMenu final : public QMenu {
 public:
  using QMenu::QMenu;
  void initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const override {
    QMenu::initStyleOption(option, action);
    if (action->data().isValid()) {
      option->text = action->data().toString();
    } else if (!action->isSeparator()) {
      // Headings are skipped by keyboard navigation but need normal text contrast.
      option->state |= QStyle::State_Enabled;
      option->palette.setCurrentColorGroup(QPalette::Active);
    }
  }
};
QToolButton* tool(QHBoxLayout* layout, QString label) {
  auto* b = new QToolButton;
  b->setText(label);
  b->setToolButtonStyle(Qt::ToolButtonTextOnly);
  layout->addWidget(b);
  return b;
}
QString valueLabel(const Json& v) {
  if (!v.is_array()) return display(v);
  QStringList path;
  for (const auto& part : v) path << display(part);
  return path.join(" / ");
}
Json joined(const char* op, Json children) {
  if (children.empty()) return nullptr;
  if (children.size() == 1) return children.front();
  return {{op, children}};
}
// Remove one occurrence, preserving the surrounding Boolean operators.
Json removeToken(const Json& n, const Json& token, bool& removed) {
  if (!removed && n == token) {
    removed = true;
    return nullptr;
  }
  for (auto key : {"all", "any"})
    if (n.contains(key)) {
      auto list = Json::array();
      for (const auto& child : n.at(key)) {
        auto next = removeToken(child, token, removed);
        if (!next.is_null()) list.push_back(next);
      }
      return joined(key, list);
    }
  return n;
}
Json itemQuery(Item* item) {
  if (!item || item->data(0, Qt::UserRole).isNull()) return nullptr;
  return Json::parse(item->data(0, Qt::UserRole).toString().toStdString());
}
constexpr int Key = Qt::UserRole + 1, Saved = Key + 1;

}  // namespace
Search::Search(Catalog* c, MainWindow* win, bool readOnly)
    : QWidget(c), query(emptyQuery()), catalog(c), window(win), safe(readOnly) {
  setObjectName("searchBar");
  pool.setMaxThreadCount(4);  // Hypothesis: independent facet, navigation, count and write tasks.
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  searchLine = new QHBoxLayout;
  layout->addLayout(searchLine);
  edit = new QLineEdit;
  edit->setObjectName("searchText");
  edit->setClearButtonEnabled(true);
  edit->setPlaceholderText(tr("Search assets"));
  edit->setAccessibleName(tr("Search assets"));
  searchLine->addWidget(edit, 1);
  auto* line = new QHBoxLayout;
  searchLine->addLayout(line);
  scope = new QComboBox;
  scope->setObjectName("libraryScope");
  scope->setAccessibleName(tr("Search in"));
  scope->addItems({tr("This Library"), tr("All Libraries")});
  scope->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  line->addWidget(scope);
  auto* notice = new QHBoxLayout;
  layout->addLayout(notice);
  skipped = plain("skippedLibraries");
  skipped->hide();
  notice->addWidget(skipped, 1);
  includeReady = tool(notice, tr("Refresh"));
  includeReady->setObjectName("refreshLibraries");
  includeReady->hide();
  connect(includeReady, &QToolButton::clicked, this, [this] { apply(query, false, panelGroups); });
  connect(scope, &QComboBox::currentIndexChanged, this, [this](int index) {
    auto next = query;
    next["scope"] = index ? "all" : "library";
    apply(next, false, panelGroups);
  });
  toggle = tool(line, tr("Filters"));
  toggle->setObjectName("facetToggle");
  toggle->setCheckable(true);
  toggle->setChecked(true);
  compact = tool(line, tr("More"));
  compact->setObjectName("facetMore");
  compact->setFocusPolicy(Qt::StrongFocus);
  compact->setPopupMode(QToolButton::InstantPopup);
  compact->hide();
  builder = tool(line, {});
  save = tool(line, {});
  error = plain("queryError");
  writeError = plain("writeError");
  for (auto* e : {error, writeError}) {
    layout->addWidget(e);
    e->hide();
  }
  auto* scroll = new QScrollArea;
  tokens = scroll;
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* content = new QWidget;
  chips = new QHBoxLayout(content);
  chips->setContentsMargins(0, 0, 0, 0);
  chips->setSizeConstraint(QLayout::SetMinimumSize);
  scroll->setWidget(content);
  scroll->setWidgetResizable(true);
  scroll->setFixedHeight(fontMetrics().height() + 30);
  layout->addWidget(scroll);
  scroll->hide();
  panel = new QWidget;
  panel->setObjectName("facets");
  auto* bar = new QHBoxLayout(panel);
  bar->setContentsMargins(0, 0, 0, 0);
  progress = plain("facetStatus");
  for (const auto& [field, title] : QList<QPair<QString, QString>>{{"tag", tr("Tag")},
                                                                   {"format", tr("Format")},
                                                                   {"category", tr("Category")},
                                                                   {"source", tr("Source")},
                                                                   {"state", tr("State")}}) {
    if (field == "state") {
      bar->addWidget(progress, 1);
      bar->addSpacing(style()->pixelMetric(QStyle::PM_LayoutHorizontalSpacing));
    }
    auto* b = tool(bar, title);
    b->setFocusPolicy(Qt::StrongFocus);
    if (field == "state") {
      b->setToolTip(tr("Asset state: file health and pending review"));
      b->setAccessibleDescription(b->toolTip());
    }
    b->setObjectName("facet_" + field);
    b->setPopupMode(QToolButton::InstantPopup);
    b->setMenu(field == "state" ? new StateMenu(b) : new QMenu(b));
    if (field == "state") b->menu()->setObjectName(b->objectName());
    buttons[field] = b;
  }
  order = new QLabel;
  bar->addWidget(order);
  layout->addWidget(panel);
  connect(toggle, &QToolButton::toggled, this,
          [this](bool show) { panel->setVisible(show && compact->isHidden()); });
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  formats = new QLabel;
  formats->setObjectName("formatsState");
  retry = new QToolButton;
  formats->hide();
  retry->hide();
  tree = new QTreeWidget;
  tree->setObjectName("navigationTree");
  tree->setHeaderLabels({tr("Browse"), tr("Assets")});
  tree->header()->setStretchLastSection(false);
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  tree->setUniformRowHeights(true);
  tree->setContextMenuPolicy(Qt::CustomContextMenu);
  auto* menuKey = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F10), tree);
  menuKey->setContext(Qt::WidgetShortcut);
  connect(menuKey, &QShortcut::activated, tree, [this] {
    if (auto* item = tree->currentItem())
      tree->customContextMenuRequested(tree->visualItemRect(item).center());
  });
  connect(tree, &QTreeWidget::customContextMenuRequested, this, [this](QPoint pt) {
    auto* item = tree->itemAt(pt);
    if (!item) item = tree->currentItem();
    if (item && !item->parent() && item->data(0, Qt::UserRole + 50).isValid()) {
      tree->setCurrentItem(item);
      window->libraryMenu(tree, tree->viewport()->mapToGlobal(tree->visualItemRect(item).bottomLeft()),
                          item->data(0, Qt::UserRole + 50).toString().toStdString());
      return;
    }
    if (!item || (!item->data(0, Saved).isValid() && itemQuery(item).is_null())) return;
    tree->setCurrentItem(item);
    MenuPlace place{am::contracts::CommandContext::library, {"search.copy"}};
    if (item->data(0, Saved).isValid())
      place.groups.insert(place.groups.end(), {"search.rename", "search.set", "search.remove"});
    if (auto* menu = window->contextMenu(tree, place)) {
      auto q = itemQuery(item);
      if (!q.is_null() && !item->data(0, Saved).isValid() && q.at("where").is_object()) {
        const auto& node = q.at("where");
        if (node.value("field", "") == "tag")
          window->manageMenu(menu, node.at("value").get<std::string>(), {});
        if (node.value("field", "") == "category")
          window->manageMenu(menu, {}, node.at("value").get<std::vector<std::string>>());
      }
      menu->setAttribute(Qt::WA_DeleteOnClose);
      menu->popup(tree->viewport()->mapToGlobal(pt));
    }
  });
  connect(tree, &QTreeWidget::currentItemChanged, this, &Search::availabilityChanged);
  connect(tree, &QTreeWidget::itemClicked, this,
          [this](Item* item) { activate(item, QApplication::keyboardModifiers().testFlag(Qt::ControlModifier)); });
  connect(tree, &QTreeWidget::itemActivated, this, [this](Item* item) {
    if (!QApplication::mouseButtons())
      activate(item, QApplication::keyboardModifiers().testFlag(Qt::ControlModifier));
  });
  for (auto signal : {&QTreeWidget::itemExpanded, &QTreeWidget::itemCollapsed})
    connect(tree, signal, this, [this](Item* i) {
      auto key = i->data(0, Key).toString();
      if (i->isExpanded())
        expanded.insert(key);
      else
        expanded.remove(key);
      countExpanded();
    });
  delay.setSingleShot(true);
  delay.setInterval(250);  // Typing pause hypothesis.
  connect(&delay, &QTimer::timeout, this, &Search::submit);
  connect(edit, &QLineEdit::returnPressed, this, &Search::submit);
  suggestions = new QStringListModel(this);
  complete = new QCompleter(suggestions, this);
  complete->setCaseSensitivity(Qt::CaseInsensitive);
  // QLineEdit::setCompleter would replace the entire expression on activation.
  complete->setWidget(edit);
  connect(edit, &QLineEdit::textEdited, this, [this] {
    delay.start();
    suggest();
  });
  connect(complete, qOverload<const QString&>(&QCompleter::activated), this, [this](const QString& value) {
    if (!completions.contains(value)) return;
    edit->setText(completions.value(value));
    edit->setCursorPosition(static_cast<int>(edit->text().size()) - completionSuffix);
    if (value.endsWith(':'))
      suggest();
    else
      submit();
  });
}
Search::~Search() {
  facetStop.request_stop();
  navigationStop.request_stop();
  countStop.request_stop();
  pool.waitForDone();
}
void Search::bind() {
  auto* menu = new QMenu(compact);
  menu->setObjectName("facets");
  for (const auto key : {"tag", "format", "category", "source", "state"}) {
    auto* b = buttons.value(key);
    b->menu()->setTitle(b->text());
    menu->addMenu(b->menu());
  }
  menu->addSeparator();
  menu->addAction(window->actions.at("search.build"));
  menu->addAction(window->actions.at("search.save"));
  compact->setMenu(menu);
  builder->setDefaultAction(window->actions.at("search.build"));
  save->setDefaultAction(window->actions.at("search.save"));
  retry->setDefaultAction(window->actions.at("search.formats"));
  connect(catalog->model, &AssetListModel::projection, this, &Search::formatState);
  connect(catalog->model, &AssetListModel::detailsReady, this, &Search::highlight);
  connect(catalog->selection, &QItemSelectionModel::currentChanged, this, &Search::highlight);
  connect(this, &Search::availabilityChanged, window, &MainWindow::refresh);
}
void Search::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  const auto controls = scope->sizeHint().width() + compact->sizeHint().width() + edit->sizeHint().width();
  searchLine->setDirection(width() < controls ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  const bool fit = width() >= std::max(panel->minimumSizeHint().width(),
                                       builder->sizeHint().width() + save->sizeHint().width() +
                                           toggle->sizeHint().width() + edit->sizeHint().width() + scope->sizeHint().width() + 30);
  compact->setVisible(!fit);
  builder->setVisible(fit);
  save->setVisible(fit);
  toggle->setVisible(fit);
  panel->setVisible(fit && toggle->isChecked());
}
void Search::capture(app::Workspace& space) const {
  space.facets_visible = toggle->isChecked();
  space.navigation_expanded.clear();
  for (const auto& key : expanded) space.navigation_expanded.push_back(key.toStdString());
  std::sort(space.navigation_expanded.begin(), space.navigation_expanded.end());
}
void Search::restore(const app::Workspace& space) {
  toggle->setChecked(space.facets_visible);
  expanded.clear();
  for (const auto& key : space.navigation_expanded) expanded.insert(QString::fromStdString(key));
  QSignalBlocker guard(tree);
  for (QTreeWidgetItemIterator it(tree); *it; ++it)
    (*it)->setExpanded(expanded.contains((*it)->data(0, Key).toString()));
  countExpanded();
}
void Search::open(QString path, QString id) {
  delay.stop();
  root = path;
  library = id;
  attempted = false;
  explicitSort = false;
  formatState(false);
  panelGroups.clear();
  query = emptyQuery();
  { QSignalBlocker guard(scope); scope->setCurrentIndex(0); }
  skipped->hide();
  includeReady->hide();
  query["sort"] = {{"key", catalog->key.toStdString()}, {"dir", catalog->dir.toStdString()}};
  edit->clear();
  writeError->hide();
  error->hide();
  tree->clear();
  libraryNodes();
  vocabulary.clear();
  collections.clear();
  showQuery();
  refreshIndex();
}
void Search::libraryNodes() {
  QSignalBlocker guard(tree);
  const auto role = Qt::UserRole + 50;
  const auto& entries = window->config.libraries.entries;
  if (entries.empty()) { tree->clear(); return; }
  for (int i = tree->topLevelItemCount() - 1; i >= 0; --i) {
    auto* node = tree->topLevelItem(i);
    if (library.isEmpty() || node->data(0, role).toString() != library) delete tree->takeTopLevelItem(i);
  }
  for (const auto& ref : entries) {
    const auto id = QString::fromStdString(ref.library_id);
    const auto path = QString::fromStdU16String(ref.path.u16string());
    auto name = ref.name.empty() ? QDir(path).dirName() : QString::fromStdString(ref.name);
    const bool current = id == library;
    auto* node = current && tree->topLevelItemCount() ? tree->topLevelItem(0) : new Item(tree);
    node->setData(0, role, id);
    auto reason = window->connections->reason(ref.library_id);
    QString label = current ? tr("%1 (current)").arg(name) : name;
    if (!reason.isEmpty() && !current) label += " — " + reason + " " + tr("Locate…");
    node->setText(0, label);
    node->setToolTip(0, Qt::convertFromPlainText(label + "\n" + path));
    node->setData(0, Qt::AccessibleTextRole, label);
    auto font = node->font(0);
    font.setBold(current);
    node->setFont(0, font);
  }
}

void Search::showTag(const std::string& key) {
  apply({{"v", 1}, {"where", leaf("tag", key)},
         {"sort", {{"key", catalog->key.toStdString()}, {"dir", catalog->dir.toStdString()}}}});
}
void Search::showDamaged() {
  apply({{"v", 1}, {"trash", "include"},
         {"where", {{"any", {leaf("health", "corrupt"), leaf("health", "missing"), leaf("health", "unsupported")}}}},
         {"sort", {{"key", catalog->key.toStdString()}, {"dir", catalog->dir.toStdString()}}}});
}
void Search::showScope(bool trash) {
  const auto key = trash ? "trash" : "library";
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    auto* item = *it;
    if (item->data(0, Key).toString() != key) continue;
    tree->setCurrentItem(item);
    activate(item, false);
    return;
  }
  // The library may be open before Navigation has finished loading.
  auto q = emptyQuery();
  q["trash"] = trash ? "only" : "exclude";
  q["sort"] = {{"key", catalog->key.toStdString()}, {"dir", catalog->dir.toStdString()}};
  apply(q);
}
void Search::refreshIndex() {
  facets();
  navigate();
}
void Search::sort(QString key, QString dir) {
  explicitSort = key != "relevance";
  query["sort"] = {{"key", key.toStdString()}, {"dir", dir.toStdString()}};
  showQuery();
}
void Search::submit() {
  delay.stop();
  if (edit->text() == tr("(custom query)") && expression(query).isNull()) return;
  auto q = core::parse(edit->text().toStdString());
  if (!q) {
    auto pos = QString::fromStdString(q.error().ctx.detail);
    bool numeric = false;
    pos.toInt(&numeric);
    error->setText(tr("%1%2 — query not applied")
                       .arg(message(q.error()), numeric ? tr(" at position %1").arg(pos) : QString()));
    error->show();
    window->recordMessage(error->text(), am::log::Level::warning, q.error().message_id);
    emit availabilityChanged();
    return;
  }
  if (explicitSort || edit->text().trimmed().isEmpty())
    (*q)["sort"] = {{"key", catalog->key.toStdString()}, {"dir", catalog->dir.toStdString()}};
  (*q)["scope"] = scope->currentIndex() ? "all" : "library";
  apply(*q, false);
}
void Search::apply(Json q, bool rewrite, Json groups) {
  delay.stop();
  auto normalized = core::normalize(q);
  if (!normalized) {
    error->setText(tr("%1 — query not applied").arg(message(normalized.error())));
    error->show();
    window->recordMessage(error->text(), am::log::Level::warning, normalized.error().message_id);
    emit availabilityChanged();
    return;
  }
  // A delayed submit can arrive after a bulk refresh and a new selection.
  // Only a different filter starts a new result set.
  const bool changed = query.at("where") != normalized->at("where") ||
                       query.value("trash", "exclude") != normalized->value("trash", "exclude") ||
                       query.value("scope", "library") != normalized->value("scope", "library");
  query = *normalized;
  { QSignalBlocker guard(scope); scope->setCurrentIndex(query.at("scope") == "all" ? 1 : 0); }
  panelGroups = std::move(groups);
  error->hide();
  if (rewrite) {
    auto text = expression(query);
    edit->setText(text.isNull() ? tr("(custom query)") : text);
  }
  showQuery();
  if (changed) {
    catalog->cancel();
    catalog->selection->clear();
  }
  catalog->reload();
  membership();
  facets();
}
void Search::resume(Json saved, QString text) {
  edit->setText(text);
  apply(std::move(saved), false);
}

void Search::membership() {
  const bool all = query.value("scope", "library") == "all";
  bool ready = false;
  QStringList reasons;
  if (all) {
    const auto& active = catalog->model->sources;
    const auto available = window->connections->available();
    for (const auto& [id, reader] : active.handles) {
      auto found = available.handles.find(id);
      if (found == available.handles.end() || found->second != reader) {
        catalog->inspector->reset();
        apply(query, false, panelGroups);
        return;
      }
    }
    for (const auto& ref : window->config.libraries.entries) {
      if (active.handles.contains(ref.library_id)) continue;
      auto problem = window->connections->reason(ref.library_id);
      if (problem.isEmpty()) {
        ready = true;
        problem = tr("Ready to include");
      }
      auto name = ref.name.empty() ? QDir(QString::fromStdU16String(ref.path.u16string())).dirName()
                                   : QString::fromStdString(ref.name);
      reasons << tr("%1 — %2").arg(name, problem);
    }
    if (active.refs.empty() && ready) {
      apply(query, false, panelGroups);
      return;
    }
  }
  skipped->setText(tr("Skipped: %1").arg(reasons.join(" · ")));
  skipped->setToolTip(skipped->text());
  skipped->setVisible(!reasons.isEmpty());
  includeReady->setVisible(ready);
}

void Search::showQuery() {
  while (chips->count()) {
    auto* item = chips->takeAt(0);
    if (auto* w = item->widget()) {
      w->hide();
      w->deleteLater();
    }
    delete item;
  }
  int count = 0;
  auto add = [&](auto&& self, const Json& n) -> void {
    if (n.is_null()) return;
    for (auto key : {"all", "any"})
      if (n.contains(key)) {
        for (auto& c : n.at(key)) self(self, c);
        return;
      }
    auto text = expression({{"where", n}});
    auto v = n.contains("not") ? n.at("not") : n;
    if (v.value("field", "") == "collection" && collections.contains(display(v.at("value"))))
      text = (n.contains("not") ? "-" : "") + tr("Collection: %1").arg(collections.value(display(v.at("value"))));
    if (v.value("field", "") == "review" || v.value("field", "") == "health")
      text = (n.contains("not") ? QStringLiteral("− ") : QString()) +
             (v.at("field") == "review" ? tr("Needs review") : AssetRow::healthLabel(display(v.at("value"))));
    if (text.isNull()) text = display(n);
    auto* b = tool(chips, text.replace("&", "&&") + QStringLiteral("  ×"));
    b->setObjectName("token");
    b->show();  // The layout would defer this to the event loop and blink on every rebuild.
    b->setToolTip(tr("Remove condition"));
    connect(b, &QToolButton::clicked, this, [this, n] {
      auto q = query;
      bool removed = false;
      q["where"] = removeToken(query.at("where"), n, removed);
      apply(q);
    });
    ++count;
  };
  add(add, query.at("where"));
  chips->addStretch();
  tokens->setVisible(count > 0);
  auto s = query.value("sort", Json::object());
  auto key = display(s.value("key", "added"));
  QString title;
  if (key == "relevance")
    title = tr("Relevance");
  else if (key == "title")
    title = tr("Title");
  else if (key == "files")
    title = tr("Files");
  else if (key == "modified")
    title = tr("Modified");
  else if (key == "size")
    title = tr("Size");
  else
    title = tr("Added");
  order->setText(title + (s.value("dir", "") == "asc" ? " ↑" : " ↓"));
  if (query.value("scope", "library") == "all") order->setText(tr("All libraries · %1").arg(order->text()));
  emit availabilityChanged();
}
void Search::suggest() {
  // Only locate the completion prefix. Parsing and escaping belong to the core.
  auto left = edit->text().left(edit->cursorPosition());
  auto suffix = edit->text().mid(edit->cursorPosition());
  auto start = left.lastIndexOf(QRegularExpression(QStringLiteral("[\\s(]"))) + 1;
  if (left.mid(start).startsWith('-')) ++start;
  auto fragment = left.mid(start);
  auto key = fragment.section(':', 0, 0);
  QStringList list;
  completions.clear();
  auto offer = [&](QString text, QString label = {}) {
    if (!text.isEmpty()) {
      if (label.isEmpty()) label = text;
      list << label;
      completions[label] = left.left(start) + text + suffix;
    }
  };
  if (!fragment.contains(':')) {
    for (auto p : {"tag:", "category:", "format:", "source:", "collection:", "health:", "review:", "name:", "size:", "files:",
                   "added:", "modified:", "field:", "in:trash", "trash:include"})
      if (QString(p).startsWith(fragment, Qt::CaseInsensitive)) offer(p);
  } else {
    auto value = fragment.mid(key.size() + 1);
    auto candidate = [&](Json v, QString name) {
      if (name.startsWith(value, Qt::CaseInsensitive) || value.isEmpty()) {
        auto text = expression({{"where", leaf(key.toStdString(), v)}});
        offer(text, key == "collection" ? name + "   " + text :
                    key == "tag" ? expression({{"where", leaf("tag", name.toStdString())}}) : QString());
      }
    };
    if (key == "collection") {
      for (auto it = collections.begin(); it != collections.end(); ++it)
        candidate(it.key().toStdString(), it.value());
    } else if (key == "review") {
      candidate("pending", "pending");
    } else if (vocabulary.contains(key.toStdString())) {
      for (auto& row : vocabulary.at(key.toStdString())) candidate(facetValue(row), valueLabel(row.at("value")));
    }
  }
  completionSuffix = static_cast<int>(suffix.size());
  suggestions->setStringList(list);
  complete->setCompletionPrefix({});
  if (!list.empty() && edit->hasFocus())
    complete->complete();
  else
    complete->popup()->hide();
}

template <class Work, class Done>
void Search::read(QString kind, std::stop_token token, Work work, Done done) {
  pool.start([this, path = root, id = library, hook = catalog->model->beforeRead, kind, token, work, done,
              all = scope->currentIndex() == 1] {
    if (token.stop_requested()) return;
    QElapsedTimer elapsed;
    elapsed.start();
    Json payload;
    QString problem;
    std::string messageId;
    try {
      if (hook) hook(kind, token);
      if constexpr (std::is_invocable_v<Work, Session*, std::stop_token>) {
        if (all) payload = work(nullptr, token);
        else {
          auto session = take(Session::open(path.toStdU16String(), {}, token));
          if (session.library_id() != id.toStdString()) problem = tr("The library at this location has changed.");
          else payload = work(&session, token);
        }
      } else {
        auto session = take(Session::open(path.toStdU16String(), {}, token));
        if (session.library_id() != id.toStdString()) problem = tr("The library at this location has changed.");
        else payload = work(session, token);
      }
    } catch (const am::Error& e) {
      messageId = e.message_id;
      problem = message(e);
    } catch (...) {
      problem = tr("Cannot read the catalog.");
    }
    AM_LOG(debug, "gui", "catalog.query", "Catalog query finished",
           {{"kind", kind.toStdString()}, {"duration_ms", std::int64_t(elapsed.elapsed())}, {"success", problem.isEmpty()}});
    QMetaObject::invokeMethod(
        this,
        [this, token, kind, problem, messageId, payload = std::move(payload), done] {
          if (token.stop_requested()) return;
          if (!problem.isEmpty()) {
            if (kind == "facets") {
              counting = false;
              progress->setText(tr("Unavailable"));
            }
            failure(problem, messageId);
          } else {
            try {
              done(payload);
            } catch (const am::Error& e) {
              counting = false;
              failure(message(e), e.message_id);
            }
          }
        },
        Qt::QueuedConnection);
  });
}

namespace {
Json alternatives(const Json& n) {
  if (n.is_null()) return Json::array();
  return n.contains("all") ? n.at("all") : Json::array({n});
}
// Only simple top-level terms and homogeneous OR groups participate.
// Two independent positive terms are a manual AND and stay independent.
struct Facet {
  Json positive = Json::array(), negative = Json::array(), rest = Json::array();
  Facet(const Json& where, const std::string& field, const Json& groups) {
    auto terms = alternatives(where);
    auto matches = [&](const Json& n) { return n.value("field", "") == field; };
    auto inclusion = [&](const Json& n) {
      return matches(n) || (n.contains("any") && std::all_of(n.at("any").begin(), n.at("any").end(), matches));
    };
    const bool manual = std::count_if(terms.begin(), terms.end(), inclusion) > 1;
    // The core flattens nested ANDs. Only the last inclusion added by the
    // panel may be cycled inside a manual AND, even for duplicate values.
    const auto panel = groups.value(field, Json(nullptr));
    auto last = std::find(terms.rbegin(), terms.rend(), panel);
    for (const auto& n : terms) {
      if (n.contains("not") && matches(n.at("not")))
        negative.push_back(n.at("not"));
      else if (inclusion(n) && (!manual || (last != terms.rend() && &n == &*last)))
        positive = n.contains("any") ? n.at("any") : Json::array({n});
      else
        rest.push_back(n);
    }
  }
  int state(const Json& n) const {
    auto matches = [&](const Json& item) { return sameTerm(item, n); };
    if (std::any_of(positive.begin(), positive.end(), matches)) return 1;
    return std::any_of(negative.begin(), negative.end(), matches) ? -1 : 0;
  }
  Json next(const Json& n) {
    auto current = state(n);
    auto matches = [&](const Json& item) { return sameTerm(item, n); };
    if (!current)
      positive.push_back(n);
    else if (current > 0) {
      positive.erase(std::remove_if(positive.begin(), positive.end(), matches), positive.end());
      negative.push_back(n);
    } else
      negative.erase(std::remove_if(negative.begin(), negative.end(), matches), negative.end());
    if (!positive.empty()) rest.push_back(joined("any", positive));
    for (auto& x : negative) rest.push_back({{"not", x}});
    return joined("all", rest);
  }
};
}  // namespace
bool Search::needsReview() const {
  const auto& where = query.at("where");
  auto pending = [](const Json& n) { return n.is_object() && n.value("field", "") == "review"; };
  return pending(where) || (where.contains("all") &&
                            std::any_of(where.at("all").begin(), where.at("all").end(), pending));
}
void Search::cycle(Json n) {
  auto q = query;
  q["v"] = 2;
  const auto field = n.at("field").get<std::string>();
  Facet f(query.at("where"), field, panelGroups);
  try {
    q["where"] = f.next(n);
  } catch (const am::Error& e) {
    failure(message(e), e.message_id);
    return;
  }
  auto groups = panelGroups;
  groups[field] = joined("any", f.positive);
  apply(q, true, std::move(groups));
}
void Search::facets() {
  facetStop.request_stop();
  facetStop = {};
  counting = !root.isEmpty();
  progress->setText(counting ? tr("counting…") : QString());
  for (auto* b : buttons) {
    b->setEnabled(false);
    b->menu()->menuAction()->setEnabled(false);
  }
  if (!counting) return;
  read(
      "facets", facetStop.get_token(),
      [q = query, set = catalog->model->sources](Session* s, std::stop_token stop) {
        if (q.value("scope", "library") == "all") {
          core::MultiQuery request;
          request.facets = {"tag", "format", "category", "source", "health", "review"};
          return take(set.run(request, q, stop)).at("facets");
        }
        // Hypothesis: 50 entries per menu, plus active terms beyond that limit.
        return take(s->facets(q, {"tag", "format", "category", "source", "health", "review"}, 50, stop)).at("facets");
      },
      [this](Json result) {
        auto* stateMenu = buttons.value("state")->menu();
        for (auto* button : buttons) button->menu()->clear();
        auto fill = [&](const std::string& key, QMenu* menu, const QString& section = {}) {
          const auto& rows = result.at(key);
          Facet f(query.at("where"), key, panelGroups);
          if (!section.isEmpty()) {
            // Keep section names visible even on styles that hide titled separators.
            auto* heading = menu->addAction(section);
            auto font = heading->font();
            font.setBold(true);
            heading->setFont(font);
            heading->setEnabled(false);
          }
          auto append = [&](Json n, const Json& label, const Json& count) {
            auto state = f.state(n);
            QString prefix = state > 0 ? "+  " : state < 0 ? "−  " : "    ";
            auto text = key == "health" ? AssetRow::healthLabel(display(label))
                      : key == "review" ? tr("Needs review") : valueLabel(label);
            if (!count.is_null()) text += "   " + display(count);
            const auto labelText = prefix + text.replace("&", "&&");
            auto* a = menu->addAction(section.isEmpty() ? labelText : section + " · " + labelText.trimmed());
            if (!section.isEmpty()) a->setData(labelText);
            if (key == "review" && count == 0 && !state) a->setEnabled(false);
            connect(a, &QAction::triggered, this, [this, n] { cycle(n); });
          };
          if (key == "health") {
            for (const auto value : {"ok", "warn", "corrupt", "missing", "unsupported"})
              for (const auto& r : rows)
                if (r.at("value") == value) append(leaf(key, value), value, r.at("count"));
            return;
          }
          for (const auto& r : rows) append(leaf(key, facetValue(r)), r.at("value"), r.at("count"));
          for (auto* list : {&f.positive, &f.negative})
            for (const auto& n : *list)
              if (std::none_of(rows.begin(), rows.end(),
                               [&](const Json& r) { return sameTerm(leaf(key, facetValue(r)), n); }))
                append(n, n.at("value"), nullptr);
        };
        for (const auto key : {"tag", "format", "category", "source"}) fill(key, buttons.value(key)->menu());
        fill("health", stateMenu, tr("Files"));
        stateMenu->addSeparator();
        fill("review", stateMenu, tr("Review"));
        for (auto* b : buttons) {
          b->menu()->menuAction()->setEnabled(true);
          b->setEnabled(true);
        }
        progress->clear();
        counting = false;
        emit facetsReady();
      });
}
void Search::navigate() {
  navigationStop.request_stop();
  countStop.request_stop();
  navigationStop = {};
  navigationReady = false;
  if (root.isEmpty()) return;
  if (!tree->topLevelItemCount()) new Item(tree, {tr("Library"), tr("…")});
  read(
      "navigation", navigationStop.get_token(),
      [path = root, id = library](Session& s, std::stop_token stop) {
        Json payload;
        auto list = [&](std::string group, std::string action) {
          Request req;
          req.group = group;
          req.action = action;
          auto response = take(app::edit_metadata(path.toStdU16String(), req, nullptr, id.toStdString()));
          payload[group] = Json(response.at("items"));
        };
        list("saved-search", "list");
        for (auto& row : payload.at("saved-search"))
          if (!core::normalize(row.at("query"))) row["query"] = nullptr;
        list("collection", "list");
        list("category", "tree-list");
        payload["info"] = take(s.info(stop));
        payload["fields"] =
            take(s.facets(emptyQuery(), {"tag", "format", "source", "category"}, 1000, stop)).at("facets");
        return payload;
      },
      [this](const Json& payload) { populate(payload); });
}
void Search::populate(const Json& payload) {
  {
    QSignalBlocker guard(tree);
    tree->clear();
    collections.clear();
    vocabulary = payload.at("fields");
    auto make = [&](Item* parent, QString name, QString key, Json q = nullptr, QString count = {}) {
      auto* i = new Item(parent, {name, count});
      i->setData(0, Key, key);
      if (!q.is_null()) i->setData(0, Qt::UserRole, QString::fromStdString(q.dump()));
      i->setExpanded(expanded.contains(key));
      return i;
    };
    auto* rootItem = make(tree->invisibleRootItem(), library, "library", emptyQuery());
    rootItem->setExpanded(true);
    rootItem->setData(0, Qt::UserRole + 50, library);
    const auto& info = payload.at("info");
    rootItem->setText(1, display(info.at("count")));
    auto* trash = make(rootItem, tr("Trash"), "trash", {{"v", 1}, {"where", nullptr}, {"trash", "only"}}, tr("…"));
    if (query.value("trash", "exclude") == "only" && query.at("where").is_null()) tree->setCurrentItem(trash);
    auto* searches = make(rootItem, tr("Saved searches"), "searches");
    for (const auto& r : payload.at("saved-search")) {
      auto id = display(r.at("id"));
      const auto& q = r.at("query");
      auto* i = make(searches, display(r.at("name")), "saved/" + id, q, q.is_null() ? QString() : tr("…"));
      i->setData(0, Saved, id);
    }
    auto* all = make(rootItem, tr("Collections"), "collections");
    QMap<QString, Item*> nodes;
    // Attach only after all IDs are known. Parent UUIDs need not sort before children.
    for (auto& r : payload.at("collection")) {
      auto id = display(r.at("id"));
      collections[id] = display(r.at("name"));
      auto* i = make(all, collections[id], "collection/" + id,
                     {{"v", 1}, {"where", leaf("collection", r.at("id"))}}, tr("…"));
      nodes[id] = i;
    }
    for (auto& r : payload.at("collection")) {
      auto* i = nodes.value(display(r.at("id")));
      auto* parent = nodes.value(display(r.at("parent")));
      if (r.at("kind") == "favorites") {
        all->removeChild(i);
        all->insertChild(0, i);
      } else if (parent && parent != i) {
        all->removeChild(i);
        parent->addChild(i);
      }
      i->setExpanded(expanded.contains(i->data(0, Key).toString()));
    }
    for (const auto& [field, title] : QList<QPair<QString, QString>>{{"category", tr("Categories")},
                                                                     {"tag", tr("Tags")},
                                                                     {"source", tr("Sources")},
                                                                     {"format", tr("Formats")}}) {
      auto key = field.toStdString();
      auto& rows = vocabulary.at(key);
      auto* section = make(rootItem, title, field);
      if (rows.size() == 1000) section->setText(0, tr("%1 (showing top 1000)").arg(title));
      if (field != "category") {
        for (auto& row : rows)
          make(section, display(row.at("value")), field + "/" + display(facetValue(row)),
               {{"v", 1}, {"where", leaf(key, facetValue(row))}}, display(row.at("count")));
        continue;
      }
      QMap<QString, Item*> paths;
      auto add = [&](const Json& path) {
        Item* parent = section;
        auto parts = Json::array();
        for (const auto& part : path) {
          parts.push_back(part);
          auto stable = "category/" + display(parts);
          if (!paths.contains(stable))
            paths[stable] = make(parent, display(part), stable, {{"v", 1}, {"where", leaf(key, parts)}}, tr("…"));
          parent = paths[stable];
        }
        return parent;
      };
      for (auto& row : payload.at("category")) {
        auto* i = add(row.at("path"));
        if (row.at("display").is_string() && !display(row.at("display")).isEmpty())
          i->setText(0, display(row.at("display")));
      }
      for (auto& row : rows) add(row.at("value"))->setText(1, display(row.at("count")));
      for (auto* i : paths)
        if (i->childCount()) i->setText(1, tr("…"));
    }
  }
  libraryNodes();
  navigationReady = true;
  countExpanded();
  highlight();
  showQuery();
  emit availabilityChanged();
}
void Search::countExpanded() {
  countStop.request_stop();
  countStop = {};
  if (!navigationReady) return;
  Json jobs = Json::array();
  QList<Item*> items;
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    auto* i = *it;
    if (i->text(1) != tr("…")) continue;
    bool visible = true;
    for (auto* p = i->parent(); p; p = p->parent()) visible &= p->isExpanded();
    if (!visible || (i->childCount() && !i->isExpanded() && i->data(0, Key).toString().startsWith("category/")))
      continue;
    jobs.push_back(itemQuery(i));
    items.append(i);
  }
  if (items.empty()) return;
  read(
      "counts", countStop.get_token(),
      [jobs, set = window->connections->available()](Session& s, std::stop_token stop) {
        auto result = Json::array();
        for (const auto& q : jobs) {
          if (stop.stop_requested()) break;
          core::MultiQuery request;
          request.count = true;
          auto r = q.value("scope", "library") == "all" ? set.run(request, q, stop) : s.count(q, stop);
          result.push_back(r ? r->at("count") : Json(nullptr));
        }
        return result;
      },
      [items](const Json& counts) {
        for (qsizetype n = 0; n < items.size(); ++n)
          items[n]->setText(1, counts[n].is_null() ? QStringLiteral("—") : display(counts[n]));
      });
}
void Search::highlight() {
  auto* d = catalog->model->details(catalog->selection->currentIndex().row());
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    auto key = (*it)->data(0, Key).toString();
    if (!key.startsWith("category/")) continue;
    auto font = (*it)->font(0);
    bool active = d && d->paths.contains(key);
    if (font.bold() != active) {
      font.setBold(active);
      (*it)->setFont(0, font);
    }
  }
}
void Search::activate(Item* item, bool combine) {
  auto q = itemQuery(item);
  if (q.is_null()) {
    if (item && item->data(0, Saved).isValid())
      failure(tr("This saved search is damaged or uses an unsupported version. You can rename or delete it."));
    return;
  }
  if (combine && item->data(0, Key) != "trash") {
    if (item->data(0, Saved).isValid() && (q.value("scope", "library") != query.value("scope", "library") ||
                                           q.value("trash", "exclude") != query.value("trash", "exclude"))) {
      failure(tr("Cannot combine searches with different scope or trash settings."));
      return;
    }
    q["v"] = 2;
    q["where"] = andNode(query.at("where"), q.at("where"));
    q["trash"] = query.value("trash", "exclude");
    q["scope"] = query.value("scope", "library");
    if (query.contains("sort")) q["sort"] = query.at("sort");
  } else if (!item->data(0, Saved).isValid()) {
    q["sort"] = {{"key", catalog->key.toStdString()}, {"dir", catalog->dir.toStdString()}};
  }
  apply(q);
}
void Search::failure(QString text, const std::string& id) {
  window->recordMessage(text, am::log::Level::error, id);
  writeError->setText(text);
  writeError->setVisible(!text.isEmpty());
}
void Search::formatState(bool old) {
  // Any later writer may bring the formats up to date after our update failed.
  if (outdated && !old && attempted) failure({});
  outdated = old;
  if (writing && attempted && old) return;
  if (old) window->setStatus(formats, tr("Formats are outdated"));
  formats->setVisible(old);
  retry->setVisible(old);
  emit availabilityChanged();
  if (old && !safe && !attempted && !writing) write("formats");
}
bool Search::enabled(std::string_view id) const {
  if (id == "search.build" || id == "search.focus") return true;
  auto* i = tree->currentItem();
  if (id == "search.copy") return i && i->data(0, Qt::UserRole).isValid();
  if (safe || writing || (window->bulk && window->bulk->writingLibrary())) return false;
  if (id == "search.formats") return outdated;
  if ((id == "search.save" || id == "search.set") && !error->isHidden()) return false;
  if (id == "search.save") return true;
  if (id == "search.set" && i && !i->data(0, Qt::UserRole).isValid()) return false;
  return i && i->data(0, Saved).isValid();
}
void Search::execute(std::string_view command) {
  if (!enabled(command)) return;
  if (command == "search.focus") {
    edit->setFocus();
    edit->selectAll();
    return;
  }
  if (command == "search.build") {
    const auto report = [this](const QString& text) { window->recordMessage(text, am::log::Level::warning); };
    if (auto q = search::build(this, query, report)) apply(*q);
    return;
  }
  if (command == "search.formats") return write("formats");
  auto* i = tree->currentItem();
  if (command == "search.copy") {
    auto q = itemQuery(i);
    auto printed = core::print(q);
    QApplication::clipboard()->setText(
        printed && printed->at("expressible").get<bool>() ? display(printed->at("text")) : display(q));
    return;
  }
  auto op = command == "search.save" ? std::string("add") : std::string(command.substr(7));
  auto id = op == "add" ? std::string() : i->data(0, Saved).toString().toStdString();
  auto args = Json::object();
  auto original = library;
  if (op == "add" || op == "set") args["value"] = query;
  if (op == "add" || op == "rename") {
    auto name = QInputDialog::getText(this, op == "add" ? tr("Save Search") : tr("Rename"), tr("Name"),
                                      QLineEdit::Normal, op == "add" ? QString() : i->text(0))
                    .trimmed();
    if (name.isEmpty()) return;
    args["name"] = name.toStdString();
  }
  if (op == "remove" &&
      QMessageBox::question(this, tr("Delete"), tr("Delete this saved search?")) != QMessageBox::Yes)
    return;
  if (original == library) write(op, id, args);
}
void Search::finishWrite() {
  if (!writing) return;
  QEventLoop loop;
  connect(this, &Search::availabilityChanged, &loop, [&] {
    if (!writing) loop.quit();
  });
  loop.exec(QEventLoop::ExcludeUserInputEvents);
}

void Search::write(std::string action, std::string id, Json args) {
  if (writing || safe || library.isEmpty() || !window->owner || window->finishing) return;
  writing = true;
  failure({});
  if (action == "formats") {
    attempted = true;
    window->setStatus(formats, tr("Updating formats…"));
    retry->hide();
  }
  emit availabilityChanged();
  pool.start([this, action, id, args, path = root, expected = library, hook = catalog->model->beforeRead,
              owner = window->owner, count = window->libraryAssets] {
    QElapsedTimer elapsed;
    elapsed.start();
    AM_LOG(info, "gui", "job.start", "Job started",
           {{"kind", action}, {"assets", action == "formats" ? count : std::int64_t(0)}, {"library_id", expected.toStdString()}});
    QString problem;
    std::string messageId;
    try {
      if (hook) hook("write", {});
      if (action == "formats") {
        auto r = owner->exclusive([&] {
          return app::update_library_formats(path.toStdU16String(), expected.toStdString());
        });
        if (!r) { messageId = r.error().message_id; problem = message(r.error()); }
      } else {
        Request req;
        req.group = "saved-search";
        req.action = action;
        req.id = id;
        req.args = args;
        auto r = app::edit_metadata(*owner, req);
        if (!r) { messageId = r.error().message_id; problem = message(r.error()); }
      }
    } catch (...) {
      problem = tr("Cannot write to the library.");
    }
    AM_LOG(info, "gui", "job.finish", "Job finished",
           {{"kind", action}, {"assets", action == "formats" ? count : std::int64_t(0)}, {"library_id", expected.toStdString()},
            {"outcome", std::string(problem.isEmpty() ? "succeeded" : "failed")}, {"duration_ms", std::int64_t(elapsed.elapsed())}});
    QMetaObject::invokeMethod(
        this,
        [this, path, expected, problem, messageId] {
          writing = false;
          emit availabilityChanged();
          if (path != root || library != expected) {
            formatState(outdated);
            return;
          }
          if (!problem.isEmpty()) {
            failure(problem, messageId);
            formatState(outdated);
            return;
          }
          formatState(false);
          catalog->reload();
          refreshIndex();
        },
        Qt::QueuedConnection);
  });
}
